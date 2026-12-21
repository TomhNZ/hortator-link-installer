/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 TomhNZ (hortator-link) */
/* Wi-Fi end to end on the host (block 3): the firmware's net.c, NETWORK page and PASSWORD screen, on a host flash
 * (tests/flash_host.h), against a WPA2 access point on a simulated air (tests/net/air.h). As a user would: MENU, NETWORK,
 * WI-FI ON, the network chosen, the password typed on the keys, JOINED with an address. Then: the record kept (no
 * password in it), the join by itself after a restart, a cold power-on, Ableton Link with a DJ's peer on the network
 * (block 4), the hang guard, an old MIDI LEARN map in the record's place, the save held while playing, FORGET, WI-FI OFF,
 * a wrong password. Every check prints its numbers. */
#define FELUCCA_FLASH 1
#include <stdint.h>
static uint8_t hflash[0x100000];
#define SMP_USER_XIP(k) ((const uint8_t *)hflash + 0xA0000u + (k) * 0x14000u)
#define VAR_XIP(off) ((const void *)(hflash + (off)))
#include "ui_host.h"
#include "net/air.h"

static int fails;
static void check(const char *what, int ok, const char *fmt, long a, long b)
{
    printf("%s  %s: ", ok ? "ok  " : "FAIL", what);
    printf(fmt, a, b);
    printf("\n");
    fails += !ok;
}
#define AP_PASS "hortator1"
static void run_ms(uint32_t ms)                      /* the main loop's UI turns, 1 ms each, the air between them */
{
    while (ms--) {
        fm1_ms++;
        air_tick();
        ui_input();
        if (fm1_ms % 15u == 0u) {
            ui_leds();
            ui_draw();
        }
    }
}
#define WAIT(cond, max_ms) ({ uint32_t t0_ = fm1_ms; while (!(cond) && fm1_ms - t0_ < (max_ms)) run_ms(1); fm1_ms - t0_; })
static void tap(uint32_t b) { press(b); run_ms(1); release_all(); run_ms(1); }
static void hold(uint32_t b) { uint32_t k; press(b); for (k = 0; k < 800u; k++) run_ms(1); release_all(); run_ms(1); }
static void key_tap(uint32_t k) { keys(1u << k); run_ms(1); keys(0); run_ms(1); }
static uint32_t white_key(uint32_t p)
{
    uint32_t k;
    for (k = 0; k < 27u; k++)
        if (!key_black(k) && key_place(k) == p)
            return k;
    return 0;
}
static uint32_t black_key(uint32_t f)
{
    uint32_t k;
    for (k = 0; k < 27u; k++)
        if (key_black(k) && nm_black(k) == f)
            return k;
    return 0;
}
static int type_char(char c)                         /* on the PASSWORD screen: the mode (D#), the key, its taps */
{
    uint32_t m = c >= 'a' && c <= 'z' ? 2u : c >= 'A' && c <= 'Z' ? 0u : c >= '0' && c <= '9' ? 1u : 3u, p, t, i;
    for (i = 0; i < 4u && nm.num != m; i++)
        key_tap(black_key(NB_MODE));
    for (p = 0; p < 16u; p++) {
        const char *g = nm_group(p);
        for (t = 0; g[t]; t++)
            if (g[t] == c) {
                for (i = 0; i <= t; i++)
                    key_tap(white_key(p));
                host_ticks += 900u * 1000u * FM1_TICKS_PER_US;   /* 0.9 s: kept */
                run_ms(1);
                return 1;
            }
    }
    return 0;
}
static int type_text(const char *s)
{
    while (*s)
        if (!type_char(*s++))
            return 0;
    return 1;
}
static void status(char *a, char *b) { np_status(a, b, 40); }
static int status_is(const char *want)
{
    char a[40], b[40];
    status(a, b);
    return !strncmp(a, want, strlen(want));
}
static int flash_has(const char *s)                  /* the bytes anywhere in the flash */
{
    uint32_t i, n = (uint32_t)strlen(s);
    for (i = 0; i + n <= sizeof hflash; i++)
        if (!memcmp(hflash + i, s, n))
            return 1;
    return 0;
}
static int rec_magic(void)                           /* the record's magic, 0 none */
{
    uint8_t r[NET_REC_SIZE];
    if (st_load(OBJ_WIFI, r, sizeof r) != (int)sizeof r)
        return 0;
    return r[0] | r[1] << 8 | r[2] << 16 | r[3] << 24;
}
static void net_reboot(void)                         /* RAM as after a restart: the radio off; flash and .noinit kept */
{
    memset(&wc, 0, sizeof wc);
    memset(&wc_req, 0, sizeof wc_req);
    memset(&wl, 0, sizeof wl);
    memset(own_sock, 0, sizeof own_sock);
    memset(&wn_st, 0, sizeof wn_st);
    memset(own_kmac, 0, sizeof own_kmac);
    memset(&wt, 0, sizeof wt);
    wn_scan_clear(&wc_tab);
    own_group = 0;
    own_store_ok = own_store_dirty = 0;
    net_hold = 0;
    memset(&lko, 0, sizeof lko);
    memset(&lk_nd, 0, sizeof lk_nd);
    lkf_valid = 0;
    fm1_fake_up = 0;
    fm1_fake_agc = FM1_WIFI_AGC_START;
    memset(&np, 0, sizeof np);
    memset(&ui, 0, sizeof ui);
    fm1_ms = 0;
}
static void open_network(void)                       /* HOME held: MENU; SELECT to NETWORK; OCT+ */
{
    uint32_t k;
    hold(B_HOME);
    for (k = 0; k < MI_NET; k++) {
        turn(EN_SELECT, 1);
        run_ms(1);
    }
    tap(B_OCTUP);
}

static void test_join_by_hand(void)
{
    char a[40], b[40];
    uint32_t t, k;
    np_ent_t e;
    check("MENU: NETWORK is the row before ABOUT", MI_NET + 1 == MI_ABOUT, "NETWORK %ld, ABOUT %ld", MI_NET, MI_ABOUT);
    open_network();
    check("MENU > NETWORK opens the page", ui.menu == 3, "ui.menu %ld (want %ld)", ui.menu, 3);
    check("Wi-Fi off at first, the radio not started", net_state() == NET_OFF && !host_rf_starts && status_is("OFF"),
          "state %ld, radio starts %ld", net_state(), host_rf_starts);
    tap(B_OCTUP);                                    /* row 0: WI-FI ON */
    t = WAIT(net_state() == NET_ON, 10000u);
    check("WI-FI ON: the radio starts once, the station is ready", net_state() == NET_ON && host_rf_starts == 1u &&
          fm1_wifi_is_up(), "%ld ms, radio starts %ld", t, host_rf_starts);
    t = WAIT(np_count() >= 1u, 10000u);
    k = np_ent(0, &e) && e.len == 7u && !memcmp(e.ssid, "HOMENET", 7);
    check("the scan lists the network (WPA2, heard)", k && e.sec == WN_SEC_PSK && e.heard, "%ld ms, entries %ld", t,
          np_count());
    turn(EN_SELECT, 1);
    tap(B_OCTUP);
    check("OCT+ on a new network: the PASSWORD screen", nm.kind == NK_PASS && name_on() && ui.menu == 0,
          "kind %ld, menu %ld", nm.kind, ui.menu);
    type_text("hortato");
    tap(B_OCTUP);
    check("7 characters refused: 8 TO 63 CHARACTERS", name_on() && !strcmp(ui.msg, "8 TO 63 CHARACTERS"),
          "length %ld, on %ld", nm.len, name_on());
    k = type_text("r1");
    check("typed on the keys: lower case and a digit (D# modes)", k && !strcmp(nm.s, AP_PASS), "length %ld (want %ld)",
          nm.len, 9);
    tap(B_OCTUP);
    check("OCT+ JOIN: back on the page, the password not kept", !name_on() && ui.menu == 3 && !nm.s[0],
          "menu %ld, on %ld", ui.menu, name_on());
    t = WAIT(net_state() == NET_UP, 30000u);
    status(a, b);
    check("joined: the handshake done, an address from DHCP", net_state() == NET_UP && air.m4s == 1u &&
          air.dhcp_acks >= 1u && (net_addr() & 0xFFFFFF00u) == 0xC0A83200u, "%ld ms, address .%ld", t,
          (long)(net_addr() & 0xFFu));
    printf("     status: \"%s\" / \"%s\"\n", a, b);
    check("the status: JOINED HOMENET, the dotted address", !strcmp(a, "JOINED HOMENET") && !strncmp(b, "192.168.50.", 11),
          "line 1 %ld chars, line 2 %ld chars", (long)strlen(a), (long)strlen(b));
    t = WAIT(!own_store_dirty, 2000u);
    check("the record saved (HLWF), the network in it, no password in flash",
          rec_magic() == (int)NET_MAGIC && net_saved(0) && !flash_has(AP_PASS), "%ld ms, saved networks %ld", t,
          net_saved(1) ? 2 : net_saved(0) ? 1 : 0);
    check("the page marks it JOINED", np_ent(0, &e) && e.saved == 0 && net_joined_slot() == 0, "slot %ld, joined %ld",
          e.saved, net_joined_slot());
}

static void test_auto_after_restart(void)
{
    uint8_t mac[6];
    uint32_t t;
    memcpy(mac, own_kmac, 6);
    net_reboot();
    t = WAIT(net_state() == NET_UP, 40000u);
    check("after a restart: the saved network joined by itself, within 6 s of power-on", net_state() == NET_UP &&
          !ui.menu && host_rf_starts == 2u && t <= 6000u, "%ld ms, radio starts %ld", t, host_rf_starts);
    check("the same station address after a restart", !memcmp(mac, own_kmac, 6) && (mac[0] & 3u) == 2u,
          "first octet 0x%02lx, kept %ld", mac[0], !memcmp(mac, own_kmac, 6));
}

static void test_cold_power_on(void)             /* .noinit is random after a power cut: only the whole mark holds */
{
    static const uint32_t junk[] = {0x00000001u, 0xA5A5A5A5u, 0x5246524Fu, 0xFFFFFFFFu};
    uint32_t i, ok = 1, n = host_rf_starts, t, worst = 0;
    for (i = 0; i < sizeof junk / sizeof *junk; i++) {
        net_reboot();
        net_boot.mark = junk[i];
        t = WAIT(net_state() == NET_UP, 40000u);
        ok &= net_state() == NET_UP;
        worst = t > worst ? t : worst;
    }
    check("a cold power-on, random bits where the mark is kept: Wi-Fi starts and joins, never held", ok &&
          host_rf_starts == n + 4u, "radio starts %ld of 4, slowest %ld ms", host_rf_starts - n, worst);
}

/* The steps' line against the DJ's beat at one instant, us. The host's clock moves 1 ms each read (ui_host.h fm1_ticks):
 * Link's ping round trips are whole ms (2 to 4), their midpoint can be a step off, so 2 ms is the limit here. Link's
 * own accuracy is tests/link_test.c's (0.2 ms, a 0.1 ms clock, jitter); the line must equal Link's session exactly. */
static long link_line_us;                            /* the line against the FM-1's own Link session, us */
static long link_diff_us(void)
{
    int64_t us = own_us(), d = lkf_beat(&lkf_line[lkf_cur], own_t_ref - own_rem) - lk_beat_at(&air_lk, us);
    int64_t dl = lk_beat_at(&lk_nd, us) - lk_beat_at(&air_lk, us);
    printf("     the line %ld us off the DJ's beat; Link's own session %ld us (its last measurement %ld us, round trip %ld us)\n",
           (long)(d * lk_mpb(&air_lk) / 1000000), (long)(dl * lk_mpb(&air_lk) / 1000000), (long)lk_nd.last_err,
           (long)lk_nd.last_rtt);
    link_line_us = (long)((d - dl) * lk_mpb(&air_lk) / 1000000);
    return (long)(d * lk_mpb(&air_lk) / 1000000);
}
static void test_link(void)                          /* CLK LINK (GLOBAL 1), Wi-Fi joined; the DJ comes, changes tempo, goes */
{
    char a[40], b[40];
    uint32_t t;
    long d;
    song.g[G_BPM] = 110;
    song.g[G_CLOCK] = (int16_t)CLK_LINK;
    t = WAIT(net_link_state() == NL_ALONE, 2000u);
    check("CLK LINK, no DJ yet: Link on, a session of its own at the project's tempo (110)",
          net_link_state() == NL_ALONE && net_link_bpm10() == 1100, "%ld ms, BPM x10 %ld", t, net_link_bpm10());
    check("CLK LINK, no peer: the steps on the own clock, the BPM knob's", !clk_follows() && !lkf_peer, "follows %ld, "
          "peer %ld", clk_follows(), lkf_peer);
    check("the top bar: Wi-Fi joined, three bars at -45 dBm", net_icon() == 3, "icon %ld, signal %ld dBm", net_icon(),
          wt.ema / 16);
#ifdef NET_SHOTS
    run_ms(30u);
    shot(NET_SHOTS "/link_alone.ppm");                /* (cc -DNET_SHOTS='"dir"': the top bar as drawn) */
#endif
    air_peer(124.0);
    t = WAIT(net_link_state() == NL_PEERS && net_link_bpm10() == 1240, 10000u);
    check("the DJ on the network at 124 BPM: found, one peer, its tempo", net_link_peers() == 1u &&
          net_link_bpm10() == 1240, "%ld ms, BPM x10 %ld", t, net_link_bpm10());
    check("the DJ found: CLK LINK follows the session", clk_follows() && lkf_peer, "follows %ld, peer %ld", clk_follows(),
          lkf_peer);
    check("the FM-1 joined the DJ's session; the DJ kept its own", id_eq(lk_nd.sess, air_lk.id) &&
          id_eq(air_lk.sess, air_lk.id) && lk_peers(&air_lk) == 1u, "DJ's peers %ld, DJ's BPM x10 %ld",
          lk_peers(&air_lk), (600000000L + lk_mpb(&air_lk) / 2) / lk_mpb(&air_lk));
    run_ms(3000u);
#ifdef NET_SHOTS
    shot(NET_SHOTS "/link_peer.ppm");
#endif
    d = link_diff_us();
    check("the steps' line on the DJ's beat, equal to Link's session", labs(d) <= 2000 && labs(link_line_us) <= 2,
          "%ld us off the DJ (limit 2000), %ld us off Link's session", d, link_line_us);
    np_status(a, b, 40);
    printf("     status: \"%s\" / \"%s\"\n", a, b);
    check("the NETWORK page: LINK 1 PEER, then the address", !strcmp(a, "LINK 1 PEER") && !strncmp(b, "192.168.50.", 11),
          "line 1 %ld chars, line 2 %ld chars", (long)strlen(a), (long)strlen(b));
    lk_set_tempo(&air_lk, 451128, own_us());        /* the DJ to 133 BPM */
    t = WAIT(net_link_bpm10() == 1330, 5000u);
    run_ms(2000u);
    d = link_diff_us();
    check("the DJ to 133 BPM: followed, on its beat", net_link_bpm10() == 1330 && labs(d) <= 2000, "%ld ms, %ld us off",
          t, d);
    run_ms(5000u);
    check("follow only: the DJ's tempo and session never changed by the FM-1", lk_mpb(&air_lk) == 451128 &&
          id_eq(air_lk.sess, air_lk.id), "DJ's tempo %ld us a beat, FM-1's %ld", lk_mpb(&air_lk), lk_mpb(&lk_nd));
#ifdef NET_SHOTS
    open_network();
    run_ms(30u);
    shot(NET_SHOTS "/network_link.ppm");
    hold(B_HOME);
#endif
    net_link_set_ofs(12);
    run_ms(10u);
    t = WAIT(!own_store_dirty, 2000u);
    check("OFS 12 ms: the steps' offset, saved with the Wi-Fi record", lkf_ofs_ticks == 12 * 1000 * 24 && !own_store_dirty,
          "%ld ms, offset %ld ticks", t, lkf_ofs_ticks);
    net_reboot();
    t = WAIT(net_link_state() == NL_PEERS && net_link_bpm10() == 1330, 40000u);
    check("after a restart: Wi-Fi joined and the DJ's session found by themselves, the offset kept", net_link_state() ==
          NL_PEERS && net_link_ofs() == 12, "%ld ms, offset %ld ms", t, net_link_ofs());
    air_peer(0);
    t = WAIT(net_link_state() == NL_ALONE, 3000u);
    run_ms(500u);
    check("the DJ gone (bye-bye): a session of its own, the DJ's tempo kept", net_link_state() == NL_ALONE &&
          net_link_bpm10() == 1330, "%ld ms, BPM x10 %ld", t, net_link_bpm10());
    air_peer(100.0);
    t = WAIT(net_link_state() == NL_PEERS && net_link_bpm10() == 1000, 10000u);
    run_ms(2000u);
    d = link_diff_us();
    check("the DJ back, a new session at 100 BPM: joined it, on its beat", net_link_bpm10() == 1000 && labs(d) <= 2000 &&
          id_eq(lk_nd.sess, air_lk.id) && lk_mpb(&air_lk) == 600000, "%ld ms, %ld us off", t, d);
    net_link_set_ofs(0);
    song.g[G_CLOCK] = 0;                             /* CLK INT */
    t = WAIT(lk_peers(&air_lk) == 0u, 3000u);
    check("CLK INT: Link off (bye-bye), the line stopped", net_link_state() == NL_OFF && !lkf_valid &&
          lk_peers(&air_lk) == 0u, "%ld ms, state %ld", t, net_link_state());
    air_peer(0);
    WAIT(!own_store_dirty, 2000u);
}

static void test_hang_guard(void)
{
    uint32_t n = host_rf_starts, t;
    net_reboot();
    net_boot.mark = NET_BOOT_MARK;                   /* the last radio start never finished (a hang, the watchdog) */
    run_ms(8000u);
    check("a start left unfinished: Wi-Fi held off at the next power-on", net_state() == NET_HELD &&
          host_rf_starts == n && status_is("OFF: A RADIO START FAILED"), "state %ld, radio starts %ld", net_state(),
          host_rf_starts - n);
    check("held, the record still says ON", wn_st.mode == WN_MODE_AUTO && !own_store_dirty, "mode %ld, dirty %ld",
          wn_st.mode, own_store_dirty);
    open_network();
    tap(B_OCTUP);                                    /* WI-FI ON by hand */
    t = WAIT(net_state() == NET_UP, 40000u);
    check("WI-FI ON by hand after the hold: started and joined", net_state() == NET_UP && host_rf_starts == n + 1u,
          "%ld ms, radio starts %ld", t, host_rf_starts - n);
}

static void test_forget_and_off(void)
{
    np_ent_t e;
    uint32_t d = air.deauths, t;
    turn(EN_SELECT, 1);
    run_ms(1);
    tap(B_REC);
    check("REC on the saved network: FORGOTTEN", !net_saved(0) && !strcmp(ui.msg, "FORGOTTEN"), "saved %ld, sel %ld",
          net_saved(0) ? 1 : 0, np.sel);
    check("the list still shows it, heard, not saved", np_ent(0, &e) && e.saved < 0 && e.heard, "saved %ld, heard %ld",
          e.saved, e.heard);
    turn(EN_SELECT, -5);
    run_ms(1);
    song.playing = 1;                                /* (a flash write stalls the audio: none while playing) */
    tap(B_OCTUP);                                    /* WI-FI OFF */
    t = WAIT(net_state() == NET_OFF, 3000u);
    check("WI-FI OFF: the station leaves (deauth), state OFF", net_state() == NET_OFF && air.deauths > d && !net_addr(),
          "%ld ms, deauths %ld", t, air.deauths - d);
    run_ms(500u);
    check("playing: the change waits", own_store_dirty == 1u, "dirty %ld, magic ok %ld", own_store_dirty,
          rec_magic() == (int)NET_MAGIC);
    song.playing = 0;
    run_ms(5u);
    net_reboot();
    run_ms(5000u);
    check("stopped: saved; after a restart Wi-Fi stays off, nothing kept", net_state() == NET_OFF && !net_saved(0) &&
          !own_store_dirty, "state %ld, saved networks %ld", net_state(), net_saved(0) ? 1 : 0);
}

static void test_wrong_password(void)
{
    uint32_t t, m4 = air.m4s;
    open_network();
    tap(B_OCTUP);                                    /* ON */
    WAIT(np_count() >= 1u, 10000u);
    turn(EN_SELECT, 1);
    tap(B_OCTUP);
    type_text("password");                           /* the wrong one */
    tap(B_OCTUP);
    t = WAIT(net_state() == NET_FAILED, 60000u);
    check("a wrong password: the join fails, nothing saved", net_state() == NET_FAILED && !net_saved(0) && air.m4s == m4,
          "%ld ms, reason %ld", t, net_fail());
    {
        char a[40], b[40];
        status(a, b);
        printf("     status: \"%s\" / \"%s\"\n", a, b);
        check("the status: WRONG PASSWORD? and the network", !strcmp(a, "WRONG PASSWORD?") && !strcmp(b, "HOMENET"),
              "line 1 %ld chars, line 2 %ld chars", (long)strlen(a), (long)strlen(b));
    }
}

static void test_old_learn_map(void)
{
    uint8_t learn[136];
    uint32_t t;
    memset(learn, 0x11, sizeof learn);
    learn[0] = 'H', learn[1] = 'L', learn[2] = 'R', learn[3] = 'N';   /* Hortator 1.0.1's MIDI LEARN map */
    st_save(OBJ_UPRESET0, learn, sizeof learn);
    net_reboot();
    run_ms(5000u);
    check("an old MIDI LEARN map in the record's place: ignored, Wi-Fi off, no networks", net_state() == NET_OFF &&
          !net_saved(0), "state %ld, magic ok %ld", net_state(), rec_magic() == (int)NET_MAGIC);
    open_network();
    tap(B_OCTUP);
    t = WAIT(!own_store_dirty && rec_magic() == (int)NET_MAGIC, 2000u);
    check("WI-FI ON writes the record over it (HLWF)", rec_magic() == (int)NET_MAGIC, "%ld ms, mode %ld", t, wn_st.mode);
}

int main(void)
{
    ui_host_init();
    memset(hflash, 0xFF, sizeof hflash);
    persist_boot();
    clk_dev = 0u;                                    /* CLK INT (the device setting is LINK by default): the joins on */
    song.g[G_CLOCK] = 0;                             /* their own, Link from test_link */
    check("flash found (host)", flash_ok, "flash_ok %ld, %ld", flash_ok, 0);
    air_net("HOMENET", AP_PASS, 6);
    fm1_ms = 0;
    test_join_by_hand();
    test_auto_after_restart();
    test_cold_power_on();
    test_link();
    test_hang_guard();
    test_forget_and_off();
    test_wrong_password();
    test_old_learn_map();
    printf(fails ? "net_test: %d FAILED\n" : "net_test: all passed\n", fails);
    return fails != 0;
}
