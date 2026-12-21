/* SPDX-License-Identifier: GPL-3.0-only OR MPL-2.0
 * Copyright (C) 2026 Henri David (fm1-base host/wifi_air.c)
 * Copyright (C) 2026 TomhNZ (hortator-link: cut to one WPA2 network) */
/* A WPA2-PSK access point on the host's air, for tests/net_test.c: beacons every 100 ms on its channel, the probe,
 * authentication and association answers and the 4-way handshake as the authenticator (wifi_ap.c), a DHCP server
 * (wifi_ap_dhcp.c: 192.168.50.2 on for the FM-1) and ARP (wifi_ip.c as an access point). The FM-1 hears it only on its
 * channel. A DJ's Ableton Link peer on the access point's address (air_peer: link/link.c, a session of its own). Nothing is encrypted: the MAC's CCMP is the hardware's. Included after net.c (own_rand, own_us, wc_pmk). */
#include "crypto_ap.h"                           /* (the firmware leaves these out: the PMK at once, the key wrap) */
#include "wifi_ap.c"
#include "wifi_ap_dhcp.c"
#define AIR_Q 32u
#define AIR_FRAME 640u
#define AIR_IP 0xC0A83201u                       /* 192.168.50.1: the access point and its DHCP server */
static struct {
    uint8_t on, ch, keyed, deny;                  /* deny: no association (a full network) */
    uint8_t name[WIFI_STA_SSID_MAX], name_len;
    uint8_t bssid[6];
    struct wifi_ap ap, hs;                        /* the network; the FM-1's handshake */
    struct wifi_ap_dhcp dhcp;
    struct wifi_ip ip;                            /* the access point's own side: ARP, DHCP's datagrams */
    uint32_t t_beacon;
    struct { uint8_t f[AIR_FRAME]; uint32_t n; } q[AIR_Q];
    uint32_t qr, qw;
    uint32_t frames_in, dhcp_acks, m4s, deauths;
    uint8_t txb[AIR_FRAME];
} air;
static void air_queue(const uint8_t *f, uint32_t n)
{
    if (!n || n > AIR_FRAME || air.qw - air.qr >= AIR_Q || fm1_fake_ch != air.ch)
        return;                                   /* (the FM-1 listens elsewhere, or its queue is full: lost) */
    memcpy(air.q[air.qw % AIR_Q].f, f, n);
    air.q[air.qw % AIR_Q].n = n;
    air.qw++;
}
static int32_t air_rx(uint32_t *buf, uint32_t max)   /* the RX DMA: length word (big endian), RXWI, the frame */
{
    uint8_t *b = (uint8_t *)buf;
    uint32_t n, k;
    if (air.qr == air.qw)
        return 0;
    k = air.qr++ % AIR_Q;
    n = FM1_WIFI_RXWI + air.q[k].n;
    if (n > max)
        return -1;
    b[0] = (uint8_t)(n >> 24), b[1] = (uint8_t)(n >> 16), b[2] = (uint8_t)(n >> 8), b[3] = (uint8_t)n;
    memset(b + 4, 0, FM1_WIFI_RXWI);
    b[4 + 2] = (uint8_t)air.q[k].n;
    b[4 + 3] = (uint8_t)(air.q[k].n >> 8 & 0x0Fu);
    b[4 + 8] = (uint8_t)(int8_t)-45;              /* (a good signal) */
    memcpy(b + 4 + FM1_WIFI_RXWI, air.q[k].f, air.q[k].n);
    return (int32_t)n;
}
static uint32_t air_dhcp_srv(struct wifi_ip *wip, const uint8_t *src_mac, const uint8_t *msg, uint32_t n, uint8_t *tx_buf)
{
    uint8_t rep[WIFI_AP_DHCP_MSG_MAX];
    uint32_t rl, yi;
    (void)src_mac;
    rl = wifi_ap_dhcp_reply(&air.dhcp, msg, n, rep);
    if (!rl)
        return 0;
    yi = (uint32_t)rep[16] << 24 | (uint32_t)rep[17] << 16 | (uint32_t)rep[18] << 8 | rep[19];
    if (yi)
        wifi_ip_arp_learn(wip, yi, rep + 28);
    if (rep[242] == 5u)
        air.dhcp_acks++;
    return wifi_ip_reply_udp(wip, rep + 28, 0xFFFFFFFFu, WIFI_IP_DHCP_PORT_SERVER, WIFI_IP_DHCP_PORT_CLIENT, rep, rl, tx_buf);
}
static struct lk_node air_lk;                    /* the DJ (the SC Live 4): a Link peer of its own session */
static uint8_t air_lk_on, air_lk_tx[AIR_FRAME];
static int air_lk_send(void *ctx, uint32_t ip, uint16_t port, const uint8_t *p, uint32_t n)
{
    (void)ctx;
    if (!air.on)
        return -1;
    air_queue(air_lk_tx, wifi_ip_send_udp(&air.ip, LK_MCAST_PORT, ip, port, p, n, air_lk_tx));
    return 0;
}
static void air_lk_rx(void *ctx, int64_t now, uint32_t src_ip, uint16_t src_port, uint32_t dst_ip, uint16_t dst_port,
                      const uint8_t *p, uint32_t n)
{
    (void)ctx, (void)dst_ip, (void)dst_port;
    if (air_lk_on)
        lk_rx(&air_lk, now, src_ip, src_port, p, n);
}
static void air_peer(double bpm)                 /* the DJ's Link on at bpm, a new session of its own (0: off, bye-bye) */
{
    struct lk_cfg c;
    if (air_lk_on)
        lk_enable(&air_lk, 0, own_us());
    air_lk_on = 0;
    if (bpm <= 0.0)
        return;
    memset(&c, 0, sizeof c);
    c.port = LK_MCAST_PORT;
    c.send = air_lk_send;
    lk_init(&air_lk, &c, 0xA17u + (uint32_t)bpm, (int32_t)(60000000.0 / bpm + 0.5));
    lk_enable(&air_lk, 1, own_us());
    lk_set_addr(&air_lk, AIR_IP, LK_MCAST_PORT);
    air_lk_on = 1;
}
static void air_net(const char *name, const char *pass, uint32_t ch)   /* the access point on (name 0: off) */
{
    static const uint8_t BSSID[6] = {0x02, 0xA1, 0x52, 0x00, 0x00, 0x01};
    static const uint8_t SRV[4] = {192, 168, 50, 1};
    uint8_t pmk[32];
    uint32_t n = 0;
    memset(&air, 0, sizeof air);
    if (!name)
        return;
    while (name[n] && n < WIFI_STA_SSID_MAX)
        n++;
    memcpy(air.name, name, n);
    air.name_len = (uint8_t)n;
    air.ch = (uint8_t)(ch >= 1u && ch <= 13u ? ch : 6u);
    memcpy(air.bssid, BSSID, 6);
    wc_pmk(pass, air.name, n, pmk);
    wifi_ap_init(&air.ap, air.bssid, pmk, own_rand);
    wifi_ap_set_net(&air.ap, air.name, n, air.ch);
    wifi_ap_dhcp_init(&air.dhcp, SRV);
    wifi_ip_ap_init(&air.ip, air.bssid, AIR_IP, own_rand);
    air.ip.udp_srv = air_dhcp_srv;
    air.ip.udp_rx = air_lk_rx;                    /* (the DJ's Link: its port, the group) */
    (void)wifi_ip_bind(&air.ip, LK_MCAST_PORT);
    wifi_ip_join(&air.ip, LK_MCAST_IP);
    air.on = 1;
}
static int air_tx(const uint8_t *f, uint32_t len, uint32_t wcid, uint32_t ack)   /* a frame the FM-1 sent */
{
    uint32_t tl = 0, el;
    const uint8_t *e;
    (void)wcid, (void)ack;
    if (!air.on || fm1_fake_ch != air.ch || len < 24u)
        return 0;                                 /* (sent, nobody heard it) */
    air.frames_in++;
    if ((f[0] & 0x0Cu) == 0u) {                   /* management */
        uint8_t sub = f[0] & 0xFCu;
        if (sub == 0xC0u || sub == 0xA0u) {       /* deauthentication, disassociation */
            air.keyed = 0;
            air.deauths++;
            return 0;
        }
        if (sub == 0x00u && air.deny)
            return 0;
        if (wifi_ap_rx_mgmt(&air.ap, f, len, (uint64_t)own_us(), air.txb, &tl) == 1) {
            air_queue(air.txb, tl);
            if (sub == 0x00u && air.txb[0] == 0x10u && air.txb[26] == 0 && air.txb[27] == 0) {   /* associated: M1 */
                uint8_t eb[WIFI_AP_FRAME_MAX];
                air.keyed = 0;
                air.hs = air.ap;
                wifi_ap_start_client(&air.hs, f + 10);
                air_queue(air.txb, wifi_ap_encap_eapol(&air.ap, f + 10, eb, wifi_ap_build_m1(&air.hs, eb), air.txb));
            }
        }
        return 0;
    }
    if ((f[0] & 0x0Cu) != 0x08u || (f[1] & 0x03u) != 0x01u || memcmp(f + 4, air.bssid, 6) != 0)
        return 0;
    e = wifi_ap_unwrap_eapol(&air.ap, f, len, &el);
    if (e) {
        uint8_t eb[WIFI_AP_FRAME_MAX];
        if (air.hs.state == WIFI_AP_STATE_WAIT_M2 && wifi_ap_rx_m2(&air.hs, e, el) == 0)
            air_queue(air.txb, wifi_ap_encap_eapol(&air.ap, f + 10, eb, wifi_ap_build_m3(&air.hs, eb), air.txb));
        else if (air.hs.state == WIFI_AP_STATE_WAIT_M4 && wifi_ap_rx_m4(&air.hs, e, el) == 0)
            air.keyed = 1, air.m4s++;
        return 0;
    }
    if (!air.keyed)
        return 0;
    {
        uint32_t hl = (f[0] & 0x80u) ? 26u : 24u;
        if (len >= hl + 8u + 20u && f[hl + 6u] == 0x08u && f[hl + 7u] == 0x00u) {   /* IPv4: where its source is */
            const uint8_t *ip = f + hl + 8u;
            wifi_ip_arp_learn(&air.ip, (uint32_t)ip[12] << 24 | (uint32_t)ip[13] << 16 | (uint32_t)ip[14] << 8 | ip[15], f + 10);
        }
    }
    if (wifi_ip_rx_frame(&air.ip, f, len, own_us(), air.txb, &tl) == 1)
        air_queue(air.txb, tl);
    return 0;
}
static void air_tick(void)                        /* every simulated millisecond (fm1_ms) */
{
    fm1_fake_tx = air_tx;
    fm1_fake_rx = air_rx;
    if (air.on && fm1_ms - air.t_beacon >= 100u) {
        air.t_beacon = fm1_ms;
        air_queue(air.txb, wifi_ap_build_beacon(&air.ap, (uint64_t)fm1_ms * 1000u, air.txb));
    }
    if (air_lk_on)
        lk_poll(&air_lk, own_us());
}
