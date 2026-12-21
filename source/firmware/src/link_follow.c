/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 TomhNZ (hortator-link) */
/* CLK LINK (block 4): the steps follow the Ableton Link session's beat. Audio ISR state, part of seq.c.
 *
 * net.c (the UI loop) publishes the session's timeline as a line: the beat at one timer tick and its slope
 * (lkf_line). Each block, the beat at the block's end as heard (lkf.t: the output tick of the block's first sample,
 * set by audio.c at each half buffer) less the offset is the steps' target. The advance is the beats from where the
 * steps are to that target, in samples at the session's tempo. Nothing drifts: the steps' place is kept in beats.
 * PLAY waits for the session's next bar (4 beats). A target behind the steps holds them. A target more than 1/8 beat
 * away, whole bars left out, starts the pattern again at the next bar. A peer found while the own clock plays takes over
 * at the session's next bar: until then the steps run on at its tempo (lkf_take). The last peer gone: the own clock at
 * once, BPM the session's tempo to the nearest whole BPM, the steps run on (lkf_drop). */
#define LKF_BAR 4000000                      /* a bar: 4 beats in micro-beats (Link's quantum) */
#define LKF_JUMP 125000                      /* 1/8 beat: a larger phase error starts again at the bar */
#define LKF_NONE INT64_MIN                   /* a waiting start's bar not yet known (no timeline yet) */
struct lkf_line {
    uint32_t t;                              /* timer tick (fm1_ticks) */
    int32_t k20;                             /* micro-beats per 2^20 us */
    int32_t mpb;                             /* the session's tempo, us a beat */
    int64_t ub;                              /* the session's beat at t, micro-beats */
};
static struct lkf_line lkf_line[2];          /* net.c writes the other one, then makes it current */
static volatile uint8_t lkf_cur, lkf_valid;
static volatile int32_t lkf_ofs_ticks;       /* the offset (GLOBAL OFS, net.c): positive plays later */
static volatile uint8_t lkf_peer;            /* net.c: a Link peer shares the session (seq.c clk_mode) */
static struct {
    int64_t ub;                              /* the session beat the steps are at */
    int64_t start;                           /* a waiting start's bar (LKF_NONE: when the timeline comes) */
    uint32_t t, t_rem;                       /* the output tick of the next block's first sample; its fraction */
    uint32_t frac;                           /* the advance's fraction, Q32 samples */
    uint32_t sq;                             /* samples a micro-beat at the tempo, Q32 */
    uint8_t wait, run, hand;                 /* PLAY waits for the bar; the steps move; the own clock's steps run on
                                              * until that bar */
} lkf;

static __attribute__((noinline)) int64_t lkf_mul(int64_t a, int64_t b) { return a * b; }   /* (a helper: felucca-bsp
                                                     * docs/CPU.md, a 64-bit product beside a load can come out wrong) */
static void lkf_half(uint32_t t)                    /* audio.c: the half buffer being filled is heard from tick t */
{
    lkf.t = t;
    lkf.t_rem = 0;
}
static int64_t lkf_beat(const struct lkf_line *s, uint32_t t)   /* the session's beat at tick t (within a minute) */
{
    return s->ub + (lkf_mul((int32_t)(t - s->t) / (int32_t)FM1_TICKS_PER_US, s->k20) >> 20);
}
/* b's place in its bar, [0, bar): shift and subtract, the device's runtime has no 64-bit division. (The bar read from a
 * volatile: as a constant the compiler subtracted it as + -4000000, which the build's ROM address check refuses) */
static volatile uint32_t lkf_q = LKF_BAR;
static uint32_t lkf_phase(int64_t b)
{
    uint64_t n = (uint64_t)(b < 0 ? -b : b);
    uint32_t r = 0, q = lkf_q;
    int i;
    for (i = 63; i >= 0; i--) {
        r = r << 1 | (uint32_t)(n >> i & 1u);       /* (r < 2q < 2^23) */
        if (r >= q)
            r -= q;
    }
    return b < 0 && r ? q - r : r;
}
static int64_t lkf_next_bar(int64_t b)              /* the first bar line at or after beat b */
{
    uint32_t p = lkf_phase(b);
    return p ? b - p + LKF_BAR : b;
}
static void lkf_tempo(uint32_t bs)                  /* the session's tempo, samples a beat: the steps keep their place */
{
    uint32_t r;
    if (bs > 131071u)
        bs = 131071u;                                /* (20.2 BPM: clk_rescale's ratio needs bs < 2^17; Link goes to 20) */
    if (bs == midi_beat_samples)
        return;
    if (song.playing)
        clk_rescale(beat_samples(), bs);
    midi_beat_samples = bs;
    r = (bs << 12) % 1000000u;                       /* samples a micro-beat, Q32: bs x 2^32 / 10^6 in three steps of */
    lkf.sq = (bs << 12) / 1000000u << 20;            /* 32-bit long division (bs < 2^18) */
    lkf.sq += (r << 12) / 1000000u << 8;
    r = (r << 12) % 1000000u;
    lkf.sq += (r << 8) / 1000000u;
}
static void lkf_play(void)                          /* PLAY on CLK LINK: step 0 waits for the next bar */
{
    seq_start();
    lkf.wait = 1;
    lkf.run = 0;
    lkf.frac = 0;
    lkf.start = LKF_NONE;
}
static void lkf_take(void)                          /* a peer found while playing on the own clock */
{
    lkf.wait = lkf.hand = 1;
    lkf.run = 0;
    lkf.frac = 0;
    lkf.start = LKF_NONE;
}
static void lkf_stop(void)
{
    lkf.wait = lkf.run = lkf.hand = 0;
}
static void lkf_drop(void)                          /* the session left: the own clock at its tempo, nothing stops */
{
    uint32_t bs = midi_beat_samples, bpm = (FS * 60u + bs / 2u) / bs;
    bpm = bpm < (uint32_t)GP[G_BPM].min ? (uint32_t)GP[G_BPM].min : bpm > (uint32_t)GP[G_BPM].max ? (uint32_t)GP[G_BPM].max
                                                                                                     : bpm;
    if (song.playing)
        clk_rescale(bs, FS * 60u / bpm);             /* the steps keep their place in the beat */
    song.g[G_BPM] = (int16_t)bpm;
    midi_beat_samples = 0;
    midi_clock.mode = 0;
    lkf_stop();
}
/* the steps' advance in this block, samples (the block's own length while stopped: ACID's gates in real time) */
static uint32_t lkf_block(uint32_t n)
{
    const struct lkf_line *s;
    uint32_t t0 = lkf.t, q = n * (FM1_TICKS_PER_US * 1000000u) + lkf.t_rem;   /* n samples in ticks, x FS (n <= 128) */
    uint64_t acc;
    int64_t b, d;
    lkf.t += q / (uint32_t)FS;
    lkf.t_rem = q % (uint32_t)FS;
    if (!lkf_valid)
        return song.playing ? 0u : n;
    s = &lkf_line[lkf_cur];
    lkf_tempo(((uint32_t)s->mpb * 441u + 5000u) / 10000u);   /* us a beat -> samples a beat (FS 44100) */
    if (!song.playing)
        return n;
    b = lkf_beat(s, lkf.t - (uint32_t)lkf_ofs_ticks);   /* the beat at the block's end, as heard */
    if (lkf.wait) {
        if (lkf.start == LKF_NONE)
            lkf.start = lkf_next_bar(lkf_beat(s, t0 - (uint32_t)lkf_ofs_ticks));
        if (b < lkf.start)
            return lkf.hand ? n : 0u;               /* (the own clock's steps run on, at the session's tempo) */
        if (lkf.hand)
            seq_start();                             /* the pattern again from step 0 at the bar */
        lkf.wait = lkf.hand = 0;
        lkf.run = 1;                                 /* step 0 at the bar: its block's advance counts from it */
        lkf.ub = lkf.start;
    }
    d = b - lkf.ub;
    if (d < 0 || d > LKF_JUMP) {                     /* (not the usual block: a jump of the session, the clock's step) */
        int64_t e = (int64_t)lkf_phase(d + LKF_BAR / 2) - LKF_BAR / 2;   /* [-bar / 2, bar / 2) */
        lkf.ub += d - e;                             /* whole bars: the bar's phase is what counts */
        d = e;
        if (d < -LKF_JUMP || d > LKF_JUMP) {
            seq_start();                             /* the phase lost: the pattern again from the next bar */
            lkf.wait = 1;
            lkf.run = 0;
            lkf.start = lkf_next_bar(b);
            return 0;
        }
        if (d <= 0)
            return 0;                                /* ahead: wait for the session */
    }
    lkf.ub += d;
    acc = (uint64_t)lkf_mul(d, lkf.sq) + lkf.frac;
    lkf.frac = (uint32_t)acc;
    return (uint32_t)(acc >> 32);
}
