/* SPDX-License-Identifier: GPL-3.0-only OR MPL-2.0
 * Copyright (C) 2026 Henri David (the station: fm1-base device/wifi_own.c, from Optimist's wifi_conn.c, wifi_link.c)
 * Copyright (C) 2026 TomhNZ (hortator-link: Wi-Fi alone on Hortator, the radio start without Bluetooth, the record) */
/* Wi-Fi for hortator-link: a WPA2-PSK station (wifi_sta.c), its crypto (wifi_crypto.c), a small IP layer (wifi_ip.c: ARP,
 * DHCP, IGMP, UDP), the networks kept and the scan's table (wifi_nets.c), the radio's tuning (wifi_tune.c,
 * wifi_own_tune.c). Taken from fm1-base 290bd39 (device/wifi_own.c and wifi/, GPL-3.0-only OR MPL-2.0), cut to the
 * station: no access point, no JANK, no USB network, no Bluetooth.
 *
 * The radio: felucca-bsp's start-up (radio/fm1_radio.h fm1_ble_rf_init, its own calibration) and Wi-Fi side
 * (radio/fm1_wifi.h fm1_wifi_up), run once, the first time Wi-Fi is on, with the interrupts off and the sound silent:
 * the trim draws a burst of current and a flash read meanwhile can come back corrupted (fm1-base radio.c, notes/06 of
 * fm1-ble). No Bluetooth stack runs: fm1_wifi.h says the BT start-up is JieLi's Wi-Fi quick start.
 *
 * Everything runs from the UI loop (net_poll, from ui_input), one small step a call, never a loop that waits: the scan
 * (150 ms a channel), the key from a password (PBKDF2, 256 of its 8192 rounds a call), the join (auth, association, the
 * 4-way handshake), DHCP, then the IP layer and the UDP ports.
 *
 * The record: the mode (OFF, AUTO), four networks (the SSID and the WPA2 key made from the password, never the password)
 * and the station's address, in storage.c's OBJ_UPRESET0 (Hortator's MIDI LEARN map before; neither reads the other's:
 * the magics differ, and 1.0.1's load refuses a record longer than its 136 bytes). Saved from the UI loop when it
 * changed, while the transport is stopped (a flash write stalls the audio). */
#define FM1_RF_WIFI_IQ 1                 /* the Wi-Fi IQ entries kept at the start, for the tuning (a) */
#ifndef NET_HOST                         /* (the host tests: tests/net_host.h stands in for the radio) */
#include "fm1_radio.h"
#include "fm1_wifi.h"
#endif
#include "fm1_wifi_wlc.h"                /* the coexistence controller's set-up words for fm1_wifi_up (JieLi's: Apache-2.0) */
static void own_rand(uint8_t *out, uint8_t n);
#define WIFI_STA_RAND(sta, p, n) own_rand(p, n)   /* (the one random source, called directly: no call through a pointer
                                                   * in the frame handler, so the stack check, H3, follows it) */
#include "wifi_crypto.c"
#include "wifi_sta.c"
#include "wifi_ip.c"
#include "wifi_nets.c"
#include "wifi_tune.c"

#define OBJ_WIFI OBJ_UPRESET0
#define NET_MAGIC 0x46574C48u            /* "HLWF" */
#define NET_REC_SIZE (12u + WN_STORE_SIZE)

/* a radio start left unfinished (a hang, the watchdog's reset): the next power-on leaves Wi-Fi off until it is switched
 * on by hand, so a hang cannot repeat at every start (two failed starts in 30 s enter UBOOT, main.c bootguard) */
#define NET_BOOT_MARK 0x5246524Eu        /* "NRFR" */
static volatile struct {                 /* volatile: random at a cold power-on, so compared whole. Without it the
                                          * compiler, taking it for zeroed, kept one bit of it (tools/build.py checks) */
    uint32_t mark;
} net_boot __attribute__((section(".noinit")));
static uint8_t net_hold;                 /* the last power-on found a start unfinished: AUTO waits for a hand */

#define WC_CH_MS 150u                    /* one channel's listening in a scan */
#define WC_STEP_MS 400u                  /* auth / assoc: the request again after this */
#define WC_STEP_TRIES 6u                 /* .. up to this many sends (the uplink is weak: a long frame is lost often) */
#define WC_ATTEMPTS 3u                   /* the whole join, from AUTH, this many times before FAIL */
#define WC_HS_MS 6000u                   /* the 4-way's whole window */
#define WC_PRE_MS 150u                   /* after the deauth: the AP drops its record of us */
#define WC_LINK_MS 300u                  /* M4 sent -> DHCP: the AP needs this to take the key into use */
#define WC_RETRY_MS 20000u               /* AUTO: another round after a failure or nothing found */
#define WC_LOST_MS 8000u                 /* joined, and nothing heard from the AP this long (its beacons): gone */
#define WC_RADIO_MS 3000u                /* the radio is started this long after power-on at the earliest (the start's own work first) */
#define OWN_RX_MAX 1024u                 /* the largest frame taken, with its receive header (a UDP datagram of 512 B and more fits) */
#define OWN_UDP_MAX 512u                 /* the largest datagram sent */

/* ---- the radio's two buffers: main RAM below FM1_WIFI_DMA_TOP (tools/build.py checks their addresses in the map) */
static uint32_t wifi_txb[(FM1_WIFI_TX_HDR + 576u) / 4u];   /* every send is from the main loop and waits for the DMA */
static uint32_t wifi_rxb[(OWN_RX_MAX + 8u) / 4u + 1u];

/* ---- time: microseconds for the IP layer and Link (int64, no 64-bit division) */
static uint32_t own_t_ref, own_rem;
static int64_t own_us_ref = 1000000;
static int64_t own_us(void)                      /* from TIMER4 (fm1_ticks); called at least every 100 s */
{
    uint32_t t = fm1_ticks();
    own_rem += t - own_t_ref;
    own_t_ref = t;
    own_us_ref += own_rem / FM1_TICKS_PER_US;
    own_rem %= FM1_TICKS_PER_US;
    return own_us_ref;
}
static uint32_t own_ms(void) { return fm1_ms; }

/* random bytes (the SNonce, the DHCP transaction, Link's ids, the kept address): the radio's random source, the timer
 * mixed in */
static void own_rand(uint8_t *out, uint8_t n)
{
    while (n) {
        uint32_t r = fm1_ble_rng32() ^ fm1_ticks() * 2654435761u, k;
        for (k = 0; k < 4u && n; k++, n--, r >>= 8)
            *out++ = (uint8_t)r;
    }
}

/* ---- the record kept: the mode, the networks */
static struct wn_store wn_st;
static uint8_t own_kmac[6];                      /* the station's address kept in the record (0: none yet) */
static uint8_t own_store_ok, own_store_dirty;
static int8_t net_lofs;                          /* GLOBAL OFS, ms (net_link.c): the record's octet 10 */
/* the record in flash: "HLWF", the kept address, the Link offset (block 3 wrote 0 there), 1 spare, then wifi_nets.h's
 * 336 octets */
static void own_store_load(void)
{
    uint8_t rec[NET_REC_SIZE];
    if (own_store_ok)
        return;
    own_store_ok = 1;
    if (!flash_ok || st_load(OBJ_WIFI, rec, sizeof rec) != (int)sizeof rec || (rec[0] | rec[1] << 8 | (uint32_t)rec[2] << 16 | (uint32_t)rec[3] << 24) != NET_MAGIC ||
        !wn_load(&wn_st, rec + 12))
        wn_reset(&wn_st);
    else {
        memcpy(own_kmac, rec + 4, 6);
        net_lofs = (int8_t)rec[10] < -50 || (int8_t)rec[10] > 50 ? 0 : (int8_t)rec[10];
    }
    if (wn_st.mode != WN_MODE_OFF)
        wn_st.mode = WN_MODE_AUTO;               /* (the station's modes only: a record of another build's AP, MAN) */
    wn_st.rsv &= (uint8_t)~WN_RSV_SW;            /* (JANK and USB ETH are not built here) */
}
static void own_store_changed(void)
{
    own_store_dirty = 1;
}
static void own_store_poll(void)                 /* a change saved from the UI loop while stopped (a flash write) */
{
    uint8_t rec[NET_REC_SIZE];
    if (!own_store_dirty || song.playing)
        return;
    own_store_dirty = 0;
    if (!flash_ok)
        return;
    memset(rec, 0, sizeof rec);
    rec[0] = (uint8_t)NET_MAGIC, rec[1] = (uint8_t)(NET_MAGIC >> 8), rec[2] = (uint8_t)(NET_MAGIC >> 16);
    rec[3] = (uint8_t)(NET_MAGIC >> 24);
    memcpy(rec + 4, own_kmac, 6);
    rec[10] = (uint8_t)net_lofs;
    wn_save(&wn_st, rec + 12);
    (void)st_save(OBJ_WIFI, rec, sizeof rec);
}
/* ---- the radio */
static void wt_prepare(uint32_t len, uint32_t wcid, uint32_t ack);   /* (wifi_own_tune.c: a frame at the tuning's rate) */
static void wt_radio_up(void);
static void wt_heard(int8_t rssi);
/* the trims of VM records 106, 107 and 108: the SDK board's constants (fm1-base bt_own.c OWN_TRIMS, felucca-bsp
 * docs/bt/RF-CALIBRATION.md §3); 187 measured by the start itself (fm1_rf_cal_on) */
static const uint8_t NET_X106[2] = {0x0B, 0x0B}, NET_X107[7] = {1, 7, 4, 7, 11, 1, 7}, NET_X108[20], NET_X187[68];
/* the Wi-Fi side up: 1 now (or already). The first call starts the radio: about a second with the interrupts off (no
 * keys, no screen, no USB, the sound silent) */
static int own_radio_up(void)
{
    uint32_t f;
    if (fm1_wifi_is_up())
        return 1;
    net_boot.mark = NET_BOOT_MARK;
    f = irq_save();
    audio_silence();                              /* (the DMA loops the buffer meanwhile: zeros) */
    fm1_wdt_feed();
    fm1_rf_cal_on = 1;
    fm1_ble_rf_init(NET_X106, NET_X107, NET_X108, NET_X187);
    fm1_wifi_up(fm1_wlc_hi, fm1_wlc_c, FM1_WLC_N);
    fm1_wdt_feed();
    irq_restore(f);
    net_boot.mark = 0;
    wt_radio_up();                                /* (the tuning's radio side: wifi_own_tune.c) */
    return 1;
}
static void own_tx(uint32_t len, uint32_t wcid, uint32_t ack)   /* wifi_txb's frame out */
{
    wt_prepare(len, wcid, ack);
    (void)fm1_wifi_tx(wifi_txb);
}
static uint8_t *own_frame(void) { return (uint8_t *)wifi_txb + FM1_WIFI_TX_HDR; }
static void own_mac(uint8_t mac[6])              /* the station's address: the BT address the stock firmware kept, else made
                                                  * from the chip's unique ID (the same every start), locally administered */
{
    static uint8_t m[6], have;
    own_store_load();
    if (!have) {
        uint8_t vm[10];
        int have_vm = flash_ok && st_read(0x0E9000u, vm, sizeof vm) == 0;   /* VM record 102, the SDK's VM's first */
        if (!wifi_sta_get_mac(have_vm ? vm : 0, m)) {
            static const uint8_t zero[6];
            if (!memcmp(own_kmac, zero, 6)) {     /* (none kept: a new one, locally administered, kept from now) */
                own_rand(own_kmac, 6);
                own_kmac[0] = (uint8_t)((own_kmac[0] & 0xFCu) | 0x02u);
                own_store_changed();
            }
            memcpy(m, own_kmac, 6);
        }
        have = 1;
    }
    memcpy(mac, m, 6);
}
/* ---- the frames received: each to f(frame, mpdu_len, rssi, arrival), up to max a pass */
static uint32_t own_rx_n, own_rx_sec, own_rx_fps;
static int32_t own_rx_rssi_sum, own_rx_rssi;
static void own_rx(void (*f)(const uint8_t *, uint32_t, int8_t, int64_t), uint32_t max)
{
    uint32_t i;
    for (i = 0; i < max; i++) {
        int32_t n = fm1_wifi_rx(wifi_rxb, OWN_RX_MAX);
        const uint8_t *fr = (const uint8_t *)wifi_rxb + 4u;
        uint32_t mpdu;
        int64_t now;
        if (n <= 0)
            return;
        now = own_us();                           /* (the arrival: as near the DMA as the main loop gets) */
        mpdu = fm1_wifi_rx_mpdu_len(fr);
        own_rx_n++;
        own_rx_rssi_sum += (int8_t)fm1_wifi_rx_rssi(fr);
        if (mpdu + FM1_WIFI_RXWI <= (uint32_t)n)
            f(fr + FM1_WIFI_RXWI, mpdu, (int8_t)fm1_wifi_rx_rssi(fr), now);
    }
}
static void own_rx_second(void)
{
    uint32_t now = own_ms();
    if (now - own_rx_sec < 1000u)
        return;
    own_rx_sec = now;
    own_rx_fps = own_rx_n;
    own_rx_rssi = own_rx_n ? own_rx_rssi_sum / (int32_t)own_rx_n : 0;
    own_rx_n = 0;
    own_rx_rssi_sum = 0;
}

/* ---- the service once joined: the IP layer and the app's UDP ports */
#define OWN_SOCKS 1u                      /* the UDP ports: Link's (net_link.c) */
static struct {
    uint8_t on, joined, lost;                   /* lost: the AP told us to go (deauthentication, disassociation) */
    uint32_t t_heard;                             /* ms the AP was last heard (any frame from it) */
    struct wifi_sta sta;                          /* the joined station (its keys are installed in the MAC) */
    struct wifi_ip ip;
    uint32_t n_rx, n_kept, n_tx, n_tx_err;
} wl;
static struct {
    uint16_t port;
    void (*rx)(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p, uint32_t n, int64_t at_us);
    void *ctx;
} own_sock[OWN_SOCKS];
static void own_link_addr(uint32_t ip);           /* net_link.c: the address came or went */
static void own_link_poll(int64_t now);
static void wl_send(uint32_t len)                 /* what wifi_txb's frame holds, out */
{
    wt_prepare(len, 1u, 1u);                      /* (WCID 1, the AP: the MAC encrypts what carries the Protected bit) */
    if (fm1_wifi_tx(wifi_txb) == 0)
        wl.n_tx++;
    else
        wl.n_tx_err++;
}
static void own_udp_rx(void *ctx, int64_t now, uint32_t src_ip, uint16_t src_port, uint32_t dst_ip, uint16_t dst_port,
                       const uint8_t *p, uint32_t n)
{
    uint32_t i;
    (void)ctx, (void)dst_ip;
    for (i = 0; i < OWN_SOCKS; i++)
        if (own_sock[i].port == dst_port && own_sock[i].rx)
            own_sock[i].rx(own_sock[i].ctx, src_ip, src_port, p, n, now);
}
static void own_on_addr(void *ctx, uint32_t ip)
{
    (void)ctx;
    own_link_addr(ip);
}
static void own_ip_attach(void)                   /* the app's ports and the group into a fresh IP layer */
{
    uint32_t i;
    wl.ip.send = wl_send;
    wl.ip.protect = 1;                            /* (keys are in: the MAC encrypts what carries the Protected bit) */
    wl.ip.udp_rx = own_udp_rx;
    wl.ip.on_addr = own_on_addr;
    for (i = 0; i < OWN_SOCKS; i++)
        if (own_sock[i].port)
            (void)wifi_ip_bind(&wl.ip, own_sock[i].port);
}
static uint32_t own_group;                        /* the multicast group joined (net_mjoin) */
static void wl_rx(const uint8_t *f, uint32_t len, int8_t rssi, int64_t now)   /* one 802.11 frame the AP sent */
{
    uint32_t tx_len = 0, hl;
    uint8_t *txf = own_frame();
    int r;
    wl.n_rx++;
    if (len >= 24u && !memcmp(f + 10, wl.sta.bssid, 6)) {   /* the AP: still there; told us to go? */
        wl.t_heard = own_ms();
        wt_heard(rssi);
        if ((f[0] == 0xC0u || f[0] == 0xA0u) && !memcmp(f + 4, wl.sta.mac, 6))
            wl.lost = 1;
    }
    if (len < 32u || (f[0] & 0x0Cu) != 0x08u)
        return;                                   /* (data frames only) */
    hl = (f[0] & 0x80u) ? 26u : 24u;
    if (len < hl + 8u)
        return;
    if (!wifi_ip_early_filter(&wl.ip, f, len))
        return;
    wl.n_kept++;
    if (f[hl + 6u] == 0x88u && f[hl + 7u] == 0x8Eu) {   /* EAPOL: a group rekey */
        r = wifi_sta_rx_frame(&wl.sta, f, len, txf, &tx_len);
        if (r == 1)
            wl_send(tx_len);
        return;
    }
    r = wifi_ip_rx_frame(&wl.ip, f, len, now, txf, &tx_len);
    if (r == 1)
        wl_send(tx_len);
}
static void wl_poll(void)                         /* once a main-loop pass */
{
    uint32_t tx_len;
    int64_t now;
    if (!wl.on) {
        return;
    }
    own_rx(wl_rx, 6u);                            /* (a few frames a pass: the rest wait in the MAC) */
    now = own_us();
    tx_len = wifi_ip_poll(&wl.ip, now, own_frame());
    if (tx_len)
        wl_send(tx_len);
    own_link_poll(now);
}
static void wl_attach(const struct wifi_sta *s)  /* the join ended connected: keep the station for the service */
{
    wl.on = 0;
    wl.sta = *s;
    memset(wl.sta.pmk, 0, sizeof wl.sta.pmk);     /* (the PTK and GTK are all the service needs) */
    wl.joined = 1;
}
static void wl_start(void)                        /* the station is joined: DHCP, then the app's ports */
{
    int64_t now = own_us();
    wifi_ip_init(&wl.ip, wl.sta.mac, wl.sta.bssid, own_rand);
    own_ip_attach();
    wifi_ip_join(&wl.ip, own_group);
    wl.n_rx = wl.n_kept = wl.n_tx = wl.n_tx_err = 0;
    wl.lost = 0;
    wl.t_heard = own_ms();
    wl_send(wifi_ip_dhcp_start(&wl.ip, own_frame()));
    wl.ip.dhcp_t0 = now;
    wl.on = 1;
}
static void wl_stop(void)                         /* the service off (the station stays joined as far as the AP knows) */
{
    if (wl.on) {
        wl.on = 0;
        wl.ip.ip = 0;
        own_on_addr(0, 0);
    }
}

/* ---- the connection manager (Optimist's wifi_conn.c) */
enum { WC_OFF, WC_RADIO, WC_IDLE, WC_SCAN, WC_PMK, WC_AUTH, WC_ASSOC, WC_HS, WC_UP, WC_FAIL, WC_LINK, WC_PRE };
enum { WCF_NONE, WCF_NOCAL, WCF_NOAP, WCF_AUTH, WCF_ASSOC, WCF_HS, WCF_KEY, WCF_LOST };
static struct {
    uint8_t st, fail, ch, tries;
    uint8_t scan_want;                            /* the app asks for scans (its list is on screen, nothing joined) */
    uint8_t saved_join;                           /* the join in hand uses a saved key (no password was typed) */
    uint8_t joined_slot;                          /* 1 + the saved slot joined (0: none) */
    uint8_t attempt;                              /* the join's attempt (1..WC_ATTEMPTS) */
    uint8_t scan_once;                            /* one sweep asked */
    uint32_t fails;                               /* failures since the start */
    uint32_t t0, t_retry, sweeps;                 /* ms of this state's start / the last failure; scan sweeps done */
    struct wn_ap ap;                              /* the AP being joined */
    struct wifi_sta sta;
    struct wc_pmk_job job;
    uint8_t pmk[32];
} wc;
/* a request by SSID: scan, the strongest AP of it, join, save on success. pass empty and a saved network of that name: its
 * key is used. One at a time; the password is wiped once the key job has it */
static struct {
    uint8_t on, sweeps_left, ssid_len;
    uint8_t ssid[WN_SSID_MAX];
    char pass[64];
} wc_req;
static struct wn_scan wc_tab;                     /* the APs heard */
#include "wifi_own_tune.c"                       /* the tuning on the radio (wifi/wifi_tune.h) */
static int wc_auto(void) { return wn_st.mode == WN_MODE_AUTO; }   /* (saved networks joined by themselves) */
static int wc_mode_off(void) { return wn_st.mode == WN_MODE_OFF || net_hold; }   /* (a start left unfinished: OFF until switched on) */
static void wc_to(uint32_t st) { wc.st = (uint8_t)st; wc.t0 = own_ms(); }
static void wc_fail(uint32_t why) { wc.fail = (uint8_t)why; wc.fails++; wc_to(WC_FAIL); wc.t_retry = own_ms(); }
static void wc_send(uint32_t len) { own_tx(len, 1u, 1u); }
static void wc_on_scan(const uint8_t *f, uint32_t len, int8_t rssi, int64_t now)
{
    struct wn_ap ap;
    (void)now;
    if (wn_parse_beacon(f, len, wc.ch, rssi, &ap))
        wn_scan_add(&wc_tab, &ap);
}
static void wc_on_join(const uint8_t *f, uint32_t len, int8_t rssi, int64_t now)
{
    uint32_t tx_len = 0;
    (void)now;
    if (len >= 24u && !memcmp(f + 10, wc.ap.bssid, 6))
        wt_heard(rssi);                           /* (the AP's signal from the handshake on: the tuning's AGC) */
    if (wc.sta.state == WIFI_STA_STATE_CONNECTED)
        return;                                   /* (joined: what follows, the AP's group key frame, is wl_poll's) */
    if (wifi_sta_rx_frame(&wc.sta, f, len, own_frame(), &tx_len) == 1 && tx_len)
        wc_send(tx_len);                          /* (M2, M4: the station built them) */
}
static void wc_on_link(const uint8_t *f, uint32_t len, int8_t rssi, int64_t now)   /* joined, DHCP not yet: the AP's key frames
                                                   * answered (Message 3 again when our Message 4 was lost, a group key) */
{
    uint32_t tx_len = 0;
    (void)now;
    if (len >= 24u && !memcmp(f + 10, wl.sta.bssid, 6))
        wt_heard(rssi);
    if (wifi_sta_rx_frame(&wl.sta, f, len, own_frame(), &tx_len) == 1 && tx_len)
        wl_send(tx_len);
}
static void wc_drop_frame(const uint8_t *f, uint32_t len, int8_t rssi, int64_t now) { (void)f, (void)len, (void)rssi, (void)now; }

static void wc_leave(void)                        /* joined (UP, LINK): tell the AP (deauth, reason 3), the MAC's key cleared
                                                   * first so the frame goes out plain; then the service stops */
{
    if (wc.st == WC_UP || wc.st == WC_LINK) {
        wifi_sta_clear_hw_keys();
        wc_send(wifi_sta_build_deauth(&wc.sta, own_frame()));
    }
    wl_stop();
    wl.joined = 0;
    wc.joined_slot = 0;
    memset(&wc_req, 0, sizeof wc_req);            /* (a request still waiting for its AP: and its password: dropped) */
}
static void wc_enable(int on)
{
    if (!on) {
        wc_leave();
        wc.scan_want = 0;
        wc_to(WC_OFF);
        return;
    }
    if (wc.st == WC_OFF || wc.st == WC_FAIL)
        wc_to(WC_RADIO);
}
static void wc_scan_clear(void) { wn_scan_clear(&wc_tab); wc.sweeps = 0; }
static void wc_join(const struct wn_ap *ap, const uint8_t *pmk, const char *pass)
{
    if (wc.st == WC_OFF || wc.st == WC_RADIO)
        return;
    wc_leave();                                   /* (one AP at a time: the old one told) */
    wifi_sta_clear_hw_keys();                     /* (the MAC as at boot: no key left from the last join) */
    wc.ap = *ap;
    wc.attempt = 1;
    if (pmk) {
        memcpy(wc.pmk, pmk, 32);
        wc.saved_join = 1;
        wc_to(WC_PMK);                            /* (no rounds to do: the next pass goes on) */
        wc.job.done = 1;
    } else {
        wc.saved_join = 0;
        wc_pmk_begin(&wc.job, pass, ap->ssid, ap->ssid_len);
        wc_to(WC_PMK);
    }
}
static void wc_start_auth(void)
{
    uint8_t mac[6];
    own_mac(mac);
    wifi_sta_set_mac_regs(mac, wc.ap.bssid, wc.ap.ch);
    wifi_sta_init(&wc.sta, mac, own_rand);
    wifi_sta_set_pmk(&wc.sta, wc.pmk, wc.ap.ssid, wc.ap.ssid_len);
    wifi_sta_set_ap(&wc.sta, wc.ap.bssid);
    wc.sta.state = WIFI_STA_STATE_AUTH;
    wc.tries = 0;
    wc_to(WC_PRE);
    wc_send(wifi_sta_build_deauth(&wc.sta, own_frame()));   /* (an association left from before, a reboot: gone) */
}
static void wc_retry_or_fail(uint32_t why)        /* the join again from AUTH (a new SNonce) while attempts are left */
{
    if (wc.attempt < WC_ATTEMPTS) {
        wc.attempt++;
        wc_start_auth();
        return;
    }
    wc_fail(why);
}
static void wc_sweep(void)                        /* a scan from channel 1 */
{
    wc.ch = 1;
    fm1_wifi_mac_wr(FM1_WIFI_RX_FILTER, FM1_WIFI_RX_FILTER_ALL);
    fm1_wifi_set_channel(wc.ch);
    wc_to(WC_SCAN);
}
/* a join by name; 0 accepted, -1 the manager is off (MODE OFF, AP) or the name is bad, -2 no password and not a saved
 * network, -3 the radio is not up yet */
static int wc_request(const uint8_t *ssid, uint32_t len, const char *pass)
{
    uint32_t i;
    if (wc_mode_off() || len < 1u || len > WN_SSID_MAX)
        return -1;
    if (wc.st == WC_OFF || wc.st == WC_RADIO)
        return -3;
    if ((!pass || !pass[0]) && wn_find(&wn_st, ssid, len) < 0)
        return -2;
    wc_leave();
    memset(&wc_req, 0, sizeof wc_req);
    memcpy(wc_req.ssid, ssid, len);
    wc_req.ssid_len = (uint8_t)len;
    if (pass)
        for (i = 0; pass[i] && i < 63u; i++)
            wc_req.pass[i] = pass[i];
    wc_req.on = 1;
    wc_req.sweeps_left = 3u;                      /* sweeps to find it before NOT FOUND */
    wc.joined_slot = 0;
    wc_scan_clear();
    wc_sweep();
    return 0;
}
static int wc_auto_pick(int *slot)                /* AUTO: the strongest AP of the most recent saved network heard */
{
    uint32_t i;
    for (i = 0; i < WN_SLOTS; i++) {
        int a;
        if (wn_st.n[i].used != 1u)
            continue;
        a = wn_scan_best_for(&wc_tab, wn_st.n[i].ssid, wn_st.n[i].ssid_len);
        if (a >= 0 && wc_tab.ap[a].sec == WN_SEC_PSK) {
            *slot = (int)i;
            return a;
        }
    }
    return -1;
}
static void wc_scan_step(void)
{
    uint32_t now = own_ms();
    int slot = 0, a;
    own_rx(wc_on_scan, 8u);
    if (now - wc.t0 < WC_CH_MS)
        return;
    if (wc.ch < 13u) {
        wc.ch++;
        fm1_wifi_set_channel(wc.ch);
        wc.t0 = now;
        return;
    }
    wc.sweeps++;
    wc.t_retry = now;
    wc.scan_once = 0;
    if (wc_req.on) {                              /* a request by name: its strongest AP, or another sweep, or NOT FOUND */
        a = wn_scan_best_for(&wc_tab, wc_req.ssid, wc_req.ssid_len);
        if (a >= 0) {
            int sv = wn_find(&wn_st, wc_req.ssid, wc_req.ssid_len);
            char pw[64];                          /* (a copy: wc_join's wc_leave wipes wc_req, and the key job takes this one) */
            wc_req.on = 0;
            if (!wc_req.pass[0] && sv < 0) {      /* (forgotten while it was being looked for) */
                memset(&wc_req, 0, sizeof wc_req);
                wc_fail(WCF_NOAP);
                return;
            }
            memcpy(pw, wc_req.pass, sizeof pw);
            memset(&wc_req, 0, sizeof wc_req);
            if (pw[0])
                wc_join(&wc_tab.ap[a], 0, pw);
            else
                wc_join(&wc_tab.ap[a], wn_st.n[sv].pmk, 0);
            memset(pw, 0, sizeof pw);
        } else if (--wc_req.sweeps_left == 0u) {
            memset(&wc_req, 0, sizeof wc_req);
            wc_fail(WCF_NOAP);
        } else {
            wc.ch = 1;
            fm1_wifi_set_channel(wc.ch);
            wc.t0 = now;
        }
        return;
    }
    if (wc_auto() && !wl.joined && (a = wc_auto_pick(&slot)) >= 0) {
        wc_join(&wc_tab.ap[a], wn_st.n[slot].pmk, 0);
        return;
    }
    if (wc.scan_want) {                           /* the app's list is on screen: another sweep, the table kept */
        wc.ch = 1;
        fm1_wifi_set_channel(wc.ch);
        wc.t0 = now;
    } else {
        wc_to(WC_IDLE);
    }
}
static void wc_poll(void)                         /* once a main-loop pass: one step */
{
    uint32_t now = own_ms();
    if (wc_mode_off() && wc.st != WC_OFF && wc.st != WC_RADIO) {   /* MODE OFF, in any state: everything stops */
        wc_enable(0);
        return;
    }
    switch (wc.st) {
    case WC_OFF:
        if (!wc_mode_off())
            wc_to(WC_RADIO);
        break;
    case WC_RADIO: {
        int r;
        if (wc_mode_off()) {
            wc_to(WC_OFF);
            break;
        }
        if (now < WC_RADIO_MS)
            break;
        r = own_radio_up();
        if (r < 0) {
            wc_fail(WCF_NOCAL);
            break;
        }
        if (r == 0)
            break;
        wc_scan_clear();
        wc_to(WC_IDLE);
        wc.t_retry = now - WC_RETRY_MS;           /* (AUTO: the saved networks looked for at once, not 20 s after power-on) */
        break;
    }
    case WC_IDLE:
    case WC_FAIL:
        if (wc_mode_off()) {
            wc_enable(0);
            break;
        }
        if (wc.st == WC_FAIL && wc.fail == WCF_NOCAL)
            break;
        if (wc.st == WC_FAIL && now - wc.t_retry < WC_RETRY_MS && wc_auto() && !wc.scan_want && !wc.scan_once)
            break;
        if (wc.scan_want || wc.scan_once || (wn_st.mode == WN_MODE_AUTO && wn_count(&wn_st) && now - wc.t_retry >= WC_RETRY_MS))
            wc_sweep();
        break;
    case WC_SCAN:
        wc_scan_step();
        break;
    case WC_PMK:
        if (wc_pmk_step(&wc.job, 256u, wc.pmk))
            wc_start_auth();
        break;
    case WC_PRE:
        own_rx(wc_drop_frame, 24u);               /* (whatever the AP still sends from the old association) */
        if (now - wc.t0 >= WC_PRE_MS) {
            wc_to(WC_AUTH);
            wc_send(wifi_sta_build_auth(&wc.sta, own_frame()));
            wc.tries = 1;
        }
        break;
    case WC_AUTH:
        own_rx(wc_on_join, 24u);
        if (wc.sta.state == WIFI_STA_STATE_ASSOC) {
            wc_to(WC_ASSOC);
            wc_send(wifi_sta_build_assoc_req(&wc.sta, own_frame()));
            wc.tries = 1;
        } else if (now - wc.t0 >= WC_STEP_MS) {
            if (wc.tries >= WC_STEP_TRIES) {
                wc_retry_or_fail(WCF_AUTH);
            } else {
                wc.tries++;
                wc.t0 = now;
                wc_send(wifi_sta_build_auth(&wc.sta, own_frame()));
            }
        }
        break;
    case WC_ASSOC:
        own_rx(wc_on_join, 24u);
        if (wc.sta.state >= WIFI_STA_STATE_WAIT_M1) {   /* (M1, even M3, may have come in the same pass: the HS step sees) */
            wc_to(WC_HS);
        } else if (now - wc.t0 >= WC_STEP_MS) {
            if (wc.tries >= WC_STEP_TRIES) {
                wc_retry_or_fail(WCF_ASSOC);
            } else {
                wc.tries++;
                wc.t0 = now;
                wc_send(wifi_sta_build_assoc_req(&wc.sta, own_frame()));
            }
        }
        break;
    case WC_HS:
        own_rx(wc_on_join, 24u);
        if (wc.sta.state == WIFI_STA_STATE_CONNECTED) {
            wl_attach(&wc.sta);
            if (wn_put(&wn_st, wc.ap.ssid, wc.ap.ssid_len, wc.sta.pmk) == 0) {
                own_store_changed();
                wc.joined_slot = (uint8_t)(wn_find(&wn_st, wc.ap.ssid, wc.ap.ssid_len) + 1);
            }
            wc_to(WC_LINK);
        } else if (wc.sta.state == WIFI_STA_STATE_FAILED) {
            wc_retry_or_fail(WCF_KEY);            /* (a key frame failed its check: a frame corrupted on the weak link as
                                                   * often as a wrong password: retried, WRONG PASSWORD when every attempt ends so) */
        } else if (now - wc.t0 >= WC_HS_MS) {
            wc_retry_or_fail(WCF_HS);
        }
        break;
    case WC_LINK:
        own_rx(wc_on_link, 24u);
        if (now - wc.t0 >= WC_LINK_MS) {
            wl_start();                           /* DHCP, then the app's ports */
            wc_to(WC_UP);
        }
        break;
    case WC_UP:                                   /* (wl_poll serves the link) */
        if (wl.lost || now - wl.t_heard >= WC_LOST_MS) {   /* the AP went (out of reach, off) or sent us away */
            wifi_sta_clear_hw_keys();
            wl_stop();
            wl.joined = 0;
            wc.joined_slot = 0;
            wc_fail(WCF_LOST);
            wc.t_retry = now - WC_RETRY_MS;       /* (AUTO: looks for a network again at once) */
        }
        break;
    default:
        break;
    }
}
/* ---- the UI loop's turn (ui_input) */
static void net_link_poll(void);                  /* net_link.c */
static void net_poll(void)
{
    if (!own_store_ok) {
        own_store_load();
        if (net_boot.mark == NET_BOOT_MARK && wn_st.mode != WN_MODE_OFF)
            net_hold = 1;                         /* (the last start did not finish: OFF until switched on) */
        net_boot.mark = 0;
    }
    wc_poll();
    wl_poll();
    own_rx_second();
    wt_poll();                                    /* (the tuning; the counters' second) */
    net_link_poll();
    own_store_poll();
}

/* ---- for the NETWORK page */
enum { NET_OFF, NET_STARTING, NET_ON, NET_JOINING, NET_ADDRESS, NET_UP, NET_FAILED, NET_HELD };
static int net_on(void) { own_store_load(); return wn_st.mode != WN_MODE_OFF && !net_hold; }
static void net_set(int on)                       /* WI-FI ON (AUTO: the saved networks joined by themselves) or OFF */
{
    own_store_load();
    net_hold = 0;
    if ((wn_st.mode != WN_MODE_OFF) == (on != 0))
        return;
    wn_st.mode = on ? (uint8_t)WN_MODE_AUTO : (uint8_t)WN_MODE_OFF;
    own_store_changed();
}
static int net_state(void)
{
    if (net_hold)
        return NET_HELD;
    switch (wc.st) {
    case WC_OFF: return NET_OFF;
    case WC_RADIO: return NET_STARTING;
    case WC_IDLE: case WC_SCAN: return NET_ON;
    case WC_UP: return wl.ip.ip ? NET_UP : NET_ADDRESS;
    case WC_FAIL: return NET_FAILED;
    default: return NET_JOINING;
    }
}
static int net_fail(void)                         /* NET_FAILED's reason: WCF_*; -1 DHCP failed: no address */
{
    if (wc.st == WC_UP && wl.ip.dhcp_state == WIFI_IP_DHCP_FAILED)
        return -1;
    return wc.fail == WCF_HS && !wc.saved_join ? WCF_KEY : wc.fail;   /* (a typed password: an AP drops a wrong one's
                                                                       * reply unanswered, so the handshake times out) */
}
static const struct wn_ap *net_joining(void)      /* the AP being joined, joined or failed to join, or 0 */
{
    if (wc.st == WC_FAIL)
        return wc.fail >= WCF_AUTH ? &wc.ap : 0;  /* (NOT FOUND: none was tried) */
    return wc.st < WC_PMK ? 0 : &wc.ap;
}
static uint32_t net_addr(void) { return wl.on ? wl.ip.ip : 0u; }   /* host order: 192.168.1.42 = 0xC0A8012A */
static void net_scanning(int on) { wc.scan_want = (uint8_t)(on != 0); }   /* the list on screen: scan again and again */
static const struct wn_ap *net_found(int i) { return i >= 0 && i < wc_tab.n ? &wc_tab.ap[i] : 0; }   /* strongest first */
static uint32_t net_scans(void) { return wc.sweeps; }   /* a change: net_found has new results */
/* a join by name: 0 asked; -1 Wi-Fi is off or the name is bad, -2 no password and not a saved network, -3 the radio is
 * not up yet */
static int net_join(const uint8_t *ssid, uint32_t len, const char *pass)
{
    own_store_load();
    return wc_request(ssid, len, pass);
}
static const struct wn_net *net_saved(int i)      /* the networks kept, the most recent first; 0 = none */
{
    own_store_load();
    return i >= 0 && i < (int)WN_SLOTS && wn_st.n[i].used == 1u ? &wn_st.n[i] : 0;
}
static void net_forget(int i)
{
    if (!net_saved(i))
        return;
    wn_forget(&wn_st, (uint32_t)i);
    own_store_changed();
    if (wc.joined_slot == (uint8_t)(i + 1))
        wc.joined_slot = 0;                       /* (still joined: only the key is gone) */
    else if (wc.joined_slot > (uint8_t)(i + 1))
        wc.joined_slot--;
}
static int net_joined_slot(void) { return (int)wc.joined_slot - 1; }

/* ---- UDP for Link (UI loop): its ports' datagrams to rx with their arrival (net_us), sent from a port */
static int net_udp_open(uint16_t port, void (*rx)(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p,
                                                  uint32_t n, int64_t at_us), void *ctx)
{
    uint32_t i, k = OWN_SOCKS;
    if (!port || !rx)
        return -1;
    for (i = 0; i < OWN_SOCKS; i++) {
        if (own_sock[i].port == port)
            return -1;
        if (!own_sock[i].port && k == OWN_SOCKS)
            k = i;
    }
    if (k == OWN_SOCKS)
        return -1;
    own_sock[k].port = port;
    own_sock[k].rx = rx;
    own_sock[k].ctx = ctx;
    if (wl.on)
        (void)wifi_ip_bind(&wl.ip, port);
    return 0;
}
static int net_udp_send(uint16_t src_port, uint32_t ip, uint16_t port, const void *p, uint32_t n)
{
    uint32_t len;
    if (!wl.on || !wl.ip.ip || !p || n > OWN_UDP_MAX)
        return -1;
    len = wifi_ip_send_udp(&wl.ip, src_port, ip, port, (const uint8_t *)p, n, own_frame());
    if (!len)
        return -1;
    wl_send(len);
    return 0;
}
static void net_mjoin(uint32_t group)             /* the multicast group (host order, 0 none) the ports hear */
{
    own_group = group;
    if (wl.on)
        wifi_ip_join(&wl.ip, group);
}
static int64_t net_us(void) { return own_us(); }
#include "net_link.c"                    /* Ableton Link: CLK LINK (block 4) */
