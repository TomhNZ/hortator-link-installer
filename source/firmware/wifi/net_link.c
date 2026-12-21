/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Henri David (fm1-base link/link_own.c)
 * Copyright (C) 2026 TomhNZ (hortator-link: CLK LINK, follow only, the timeline for the audio ISR) */
/* Ableton Link on hortator-link's Wi-Fi, part of net.c (the unity build). link/link.c is a C port of the tempo / beat /
 * start-stop part of Ableton's Link library (GPL-2.0-or-later, Copyright 2016 Ableton AG): a firmware with it is
 * GPL-3.0-only as a whole (LICENSING.md).
 *
 * Link runs while CLK is LINK, from the UI loop (net_poll), over the IP layer's UDP: the group 224.76.78.75 and port
 * 20808 for discovery and measurement. It follows only (CLAUDE.md): it never sets the session's tempo or its start /
 * stop, and its own session is one every other session wins over (lk_cfg.follow). When the last peer leaves, it takes
 * a session of its own again, the beat and tempo kept, so a peer coming back finds it a follower. Link's start / stop is
 * not followed: Engine OS does not share it (the SC Live 4, 20.12.2026).
 *
 * The audio ISR reads the session as a line (seq.c link_follow.c lkf_line): the beat at a timer tick and its slope,
 * published every few ms. Without Link (no network yet, Wi-Fi off) the line goes on as it was: at the project's tempo
 * if Link never ran, else at the session's last tempo. The offset (GLOBAL OFS) is kept in the Wi-Fi record. */
#include "../link/link.c"                /* (by its path: every build and test finds it) */

#define LKO_PUB_MS 4u                     /* the line for the ISR: published this often */
#define LKO_ANCHOR_US 8000000             /* without Link: the line's point moved on this often (the ISR's span) */
#define LKO_OFS_MAX 50                    /* GLOBAL OFS, ms */
static struct lk_node lk_nd;
static struct {
    uint8_t want, on, peers;             /* CLK LINK; Link runs (an address); the peers last counted */
    uint8_t opened;                      /* the port is bound and the group joined */
    uint32_t seed, t_pub;
    int64_t pub_us;                      /* the published line's point, us */
} lko;

static int own_link_send(void *ctx, uint32_t ip, uint16_t port, const uint8_t *p, uint32_t n)
{
    (void)ctx;
    return net_udp_send(LK_MCAST_PORT, ip, port, p, n);
}
static void own_link_rx(void *ctx, uint32_t src_ip, uint16_t src_port, const uint8_t *p, uint32_t n, int64_t at_us)
{
    (void)ctx;
    if (lko.on)
        lk_rx(&lk_nd, at_us, src_ip, src_port, p, n);
}
static void own_link_start(uint32_t ip)           /* an address and CLK LINK: a session of its own, then the others' */
{
    struct lk_cfg c;
    int32_t mpb = lkf_valid ? lkf_line[lkf_cur].mpb : 60000000 / song.g[G_BPM];   /* (the steps' tempo goes on: the
                                                     * session's last, else the project's) */
    c.ip = 0;
    c.port = LK_MCAST_PORT;
    c.send = own_link_send;
    c.ctx = 0;
    c.follow = 1;
    if (!lko.seed)
        own_rand((uint8_t *)&lko.seed, 4);
    lk_init(&lk_nd, &c, lko.seed, mpb);
    lk_enable(&lk_nd, 1, own_us());
    lk_set_addr(&lk_nd, ip, LK_MCAST_PORT);
    lko.on = 1;
    lko.peers = 0;
}
static void own_link_addr(uint32_t ip)            /* net.c: DHCP bound, or the address gone (0) */
{
    if (!ip) {
        if (lko.on)
            lk_set_addr(&lk_nd, 0, LK_MCAST_PORT);
        lko.on = 0;
    } else if (lko.want && !lko.on) {
        own_link_start(ip);
    } else if (lko.on) {
        lk_set_addr(&lk_nd, ip, LK_MCAST_PORT);
    }
}
static void own_link_poll(int64_t now)            /* net.c wl_poll: the timers, the peers */
{
    uint32_t p;
    if (!lko.on)
        return;
    lk_poll(&lk_nd, now);
    p = lk_peers(&lk_nd);
    if (!p && lko.peers) {                        /* the last peer gone: a follower's session again (beat, tempo kept) */
        lk_enable(&lk_nd, 0, now);
        lk_enable(&lk_nd, 1, now);
    }
    lko.peers = (uint8_t)(p > 255u ? 255u : p);
}
static void net_link(int on)                      /* CLK LINK or not (net_poll) */
{
    if (on && !lko.want) {
        lko.want = 1;
        if (!lko.opened) {
            lko.opened = 1;
            (void)net_udp_open(LK_MCAST_PORT, own_link_rx, 0);
        }
        net_mjoin(LK_MCAST_IP);
        if (wl.on && wl.ip.ip)
            own_link_start(wl.ip.ip);
    } else if (!on && lko.want) {
        if (lko.on)
            lk_enable(&lk_nd, 0, own_us());      /* (bye-bye while the address is there) */
        lko.on = 0;
        lko.want = 0;
        net_mjoin(0);
    }
}
static void lko_put(uint32_t t, int64_t us, int64_t ub, int32_t k20, int32_t mpb)   /* the line, for the ISR */
{
    struct lkf_line *l = &lkf_line[lkf_cur ^ 1u];
    l->t = t;
    l->ub = ub;
    l->k20 = k20;
    l->mpb = mpb;
    __asm__ volatile("" ::: "memory");           /* (written before it is made current) */
    lkf_cur ^= 1u;
    lkf_valid = 1;
    lko.pub_us = us;
}
static void lko_publish(void)                     /* net_poll, while CLK LINK */
{
    int64_t us = own_us(), ub;
    uint32_t t = own_t_ref - own_rem;            /* (the tick own_us_ref stands for) */
    const struct lkf_line *l = &lkf_line[lkf_cur];
    if (lko.on) {                                 /* the session at now and 2^20 us on: no division for the slope */
        ub = lk_beat_at(&lk_nd, us);
        lko_put(t, us, ub, (int32_t)(lk_beat_at(&lk_nd, us + (1 << 20)) - ub), lk_mpb(&lk_nd));
    } else if (!lkf_valid) {                      /* no session yet: the project's tempo from beat 0 */
        int32_t mpb = 60000000 / song.g[G_BPM];
        lko_put(t, us, 0, (int32_t)lk_us_to_ub(1 << 20, mpb), mpb);
    } else if (us - lko.pub_us >= LKO_ANCHOR_US) {   /* the line as it was, its point moved on */
        lko_put(t, us, lkf_beat(l, t), l->k20, l->mpb);
    }
    lkf_ofs_ticks = (int32_t)net_lofs * 1000 * (int32_t)FM1_TICKS_PER_US;
}
static void net_link_poll(void)                   /* net_poll: Link on with CLK LINK, the line published */
{
    int want = song.g[G_CLOCK] == (int16_t)CLK_LINK;
    if (want != lko.want)
        net_link(want);
    lkf_peer = (uint8_t)(lko.want && lko.on && lko.peers);   /* (seq.c clk_mode: follow the session) */
    if (!lko.want) {
        lkf_valid = 0;                            /* (CLK LINK again: the line starts afresh) */
        return;
    }
    if (fm1_ms - lko.t_pub >= LKO_PUB_MS || !lkf_valid) {
        lko.t_pub = fm1_ms;
        lko_publish();
    }
}

/* ---- for the UI (net.h) */
static int net_icon(void)                         /* the top bar's Wi-Fi: -1 off; 0 on, not joined; 1..3 joined, bars */
{                                                 /* by the AP's signal (-72 and -60 dBm) */
    int32_t dbm = wt.ema / 16;
    if (!net_on())
        return -1;
    if (net_state() != NET_UP)
        return 0;
    return !wt.ema || dbm < -72 ? 1 : dbm < -60 ? 2 : 3;
}
static int net_link_state(void)                   /* NL_*: not CLK LINK; no network yet; its own session; with peers */
{
    return !lko.want ? NL_OFF : !lko.on ? NL_WAIT : lko.peers ? NL_PEERS : NL_ALONE;
}
static uint32_t net_link_peers(void) { return lko.on ? lko.peers : 0u; }
static int32_t net_link_bpm10(void)               /* the tempo the steps follow, BPM x 10 (0: none) */
{
    int32_t mpb = lkf_valid ? lkf_line[lkf_cur].mpb : 0;
    return mpb > 0 ? (600000000 + mpb / 2) / mpb : 0;
}
static int32_t net_link_ofs(void) { own_store_load(); return net_lofs; }
static void net_link_set_ofs(int32_t ms)          /* GLOBAL OFS: kept with the Wi-Fi record (saved when stopped) */
{
    own_store_load();
    ms = ms < -LKO_OFS_MAX ? -LKO_OFS_MAX : ms > LKO_OFS_MAX ? LKO_OFS_MAX : ms;
    if (ms == net_lofs)
        return;
    net_lofs = (int8_t)ms;
    own_store_changed();
}
