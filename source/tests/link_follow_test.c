/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 TomhNZ (hortator-link) */
/* CLK LINK's steps (seq.c link_follow.c) against a simulated Link session, block by block, as the audio ISR runs them:
 * each half buffer stamped with the timer tick it is heard from (audio.c lkf_half), the session's line published as
 * net_link.c does (a point every 8 s, or at once on a change). Each 1/16 of track 0 is timed against the sample where
 * the session reaches its beat.
 *   bar       PLAY waits for the session's next bar; the first step on it
 *   steady    10 minutes at 124 BPM: every 1/16 within a block of its beat, none lost, none extra
 *   jitter    the line's point off by up to 0.4 ms each time: no restart, still within a block
 *   tempo     124 -> 133 -> 97 BPM, the line 20 ms late each time: no restart, back on the beat
 *   nudge     the session moved 0.05 beat either way: caught up, no restart; 0.5 beat: again from the next bar
 *   offset    GLOBAL OFS +20 ms: every step 20 ms later
 *   range     60, 174 and 200 BPM
 * Every check prints its numbers. */
#include "drum_host.h"
#include <math.h>
#include <stdlib.h>

static int fails;
static void check(const char *what, int ok, const char *fmt, double a, double b)
{
    printf("%s  %s: ", ok ? "ok  " : "FAIL", what);
    printf(fmt, a, b);
    printf("\n");
    fails += !ok;
}

/* the session: beat (micro-beats) = s_ub0 + (us - s_us0) x 10^6 / s_mpb; true time: sample s is heard at us_at(s) */
static double s_ub0, s_us0, s_mpb;
static uint64_t now;                                 /* samples heard since the test began */
static double us_at(double s) { return 3.0e6 + s * 1.0e6 / FS; }
static uint32_t tick_at(double s) { return (uint32_t)(uint64_t)llround(us_at(s) * FM1_TICKS_PER_US); }
static double sess_ub(double us) { return s_ub0 + (us - s_us0) * 1.0e6 / s_mpb; }
static double sample_of(double ub) { return ((ub - s_ub0) * s_mpb / 1.0e6 + s_us0 - 3.0e6) * FS / 1.0e6; }
static void sess_tempo(double bpm)                   /* the DJ's tempo from now: the beat goes on */
{
    double us = us_at((double)now);
    s_ub0 = sess_ub(us);
    s_us0 = us;
    s_mpb = floor(60.0e6 / bpm + 0.5);
}

static double pub_err_us;                            /* the next point's error (the main loop's own timing) */
static double next_pub;                              /* samples: the line's next point */
static void publish(void)                            /* net_link.c lko_put: a point now and the slope */
{
    struct lkf_line *l = &lkf_line[lkf_cur ^ 1u];
    double us = us_at((double)now);
    l->t = tick_at((double)now);
    l->ub = llround(sess_ub(us + pub_err_us));
    l->k20 = (int32_t)llround(1048576.0 * 1.0e6 / s_mpb);
    l->mpb = (int32_t)s_mpb;
    lkf_cur ^= 1u;
    lkf_valid = 1;
    next_pub = (double)now + 8.0 * FS;
}

/* track 0's hits, each against the session's 1/16 grid: the grid point its block reaches (less the offset), the step
 * the pattern plays there (16 1/16s: the bar's place), the error in samples (the step is rendered from its block's
 * start: -a block .. 0 is on the beat) */
static uint32_t A0, N0, restarts, wrong_step, was_waiting;
static double err_min, err_max;
static void hits_reset(void) { N0 = 0, wrong_step = 0, err_min = 1e9, err_max = -1e9; }
static void render_half(void)                        /* one half buffer, as the ISR: its tick, then its blocks */
{
    uint32_t k;
    lkf_half(tick_at((double)now));
    for (k = 0; k < HALF_FRAMES / CTL; k++) {
        render_mix(0, 0, CTL);
        if (lkf.wait && !was_waiting && lkf.run == 0 && N0)
            restarts++;
        was_waiting = lkf.wait;
        if (hit_age(&trk[0]) != A0) {
            double ofs_us = (double)lkf_ofs_ticks / FM1_TICKS_PER_US;
            int64_t j = llround(sess_ub(us_at((double)now + CTL / 2.0) - ofs_us) / 250000.0);
            double e = (double)now - sample_of(250000.0 * (double)j);
            A0 = hit_age(&trk[0]);
            err_min = e < err_min ? e : err_min;
            err_max = e > err_max ? e : err_max;
            wrong_step += (uint32_t)(((j % 16) + 16) % 16) != trk[0].seq_idx;
            N0++;
        }
        now += CTL;
    }
}
static void run_s(double sec)
{
    uint64_t end = now + (uint64_t)(sec * FS);
    while (now < end) {
        if ((double)now >= next_pub)
            publish();
        render_half();
    }
}
static void setup(double bpm, double beat)          /* CLK LINK, stopped; the session at beat (beats) now */
{
    uint32_t i;
    host_init();
    now = 0;
    midi_clock.mode = 0;                             /* (CLK set to LINK, as the knob: events_block's clean start) */
    lkf_valid = 0;
    lkf_ofs_ticks = 0;
    pub_err_us = 0;
    song.g[G_CLOCK] = (int16_t)CLK_LINK;
    lkf_peer = 1;                                    /* (a Link peer shares the session: CLK LINK follows it) */
    for (i = 0; i < 16u; i++)
        trk[0].step[i].on = 1;
    trk[0].p[P_SDIV] = 2;                            /* 1/16 */
    s_mpb = floor(60.0e6 / bpm + 0.5);
    s_us0 = us_at(0);
    s_ub0 = beat * 1.0e6;
    publish();
    render_half();                                   /* the mode change settles */
    A0 = hit_age(&trk[0]);
    restarts = was_waiting = 0;
    hits_reset();
}
static void play(void) { transport_req = 1; }
static double ms(double samples) { return samples * 1000.0 / FS; }
static int on_beat(double late)                      /* every step in the block that reaches its beat, the bar's step */
{
    return N0 && !wrong_step && err_min > late - (double)CTL - 2.0 && err_max < late + 2.0;
}
static void report(const char *what, int ok)
{
    printf("%s  %s: %.2f to %.2f ms, %u steps, %u off the bar's place, %u restarts\n", ok ? "ok  " : "FAIL", what,
           ms(err_min), ms(err_max), N0, wrong_step, restarts);
    fails += !ok;
}

int main(void)
{
    uint32_t i;
    printf("     a block is %u samples (%.2f ms)\n", CTL, ms(CTL));

    setup(124.0, 1.3);
    play();
    run_s(1.0);
    check("PLAY at beat 1.3: nothing before the bar", N0 == 0u && lkf.wait, "%.0f steps, waiting %.0f", N0, lkf.wait);
    run_s(0.4);
    report("PLAY: the first step on the next bar (beat 4), step 1 of the pattern", N0 >= 1u && on_beat(0) &&
           lkf.start == 4000000);

    hits_reset();
    run_s(600.0);
    report("steady, 10 min at 124 BPM: every 1/16 within a block of its beat", on_beat(0) && !restarts);
    check("steady: no 1/16 lost or extra", abs((int)N0 - (int)(600.0 * 124.0 / 15.0)) <= 1, "%.0f steps, %.0f expected",
          N0, 600.0 * 124.0 / 15.0);

    setup(124.0, 0.0);
    play();
    {
        uint32_t rs = 1;
        for (i = 0; i < 40u; i++) {                  /* a point every 8 s, each up to 0.4 ms off */
            rs = rs * 1103515245u + 12345u;
            pub_err_us = ((double)(rs >> 16 & 0x7FFu) / 2047.0 - 0.5) * 800.0;
            run_s(8.0);
        }
    }
    report("jitter: the line's point up to 0.4 ms off, 5 min: no restart, within a block (+-0.4 ms)",
           !restarts && !wrong_step && err_min > -(double)CTL - 20.0 && err_max < 20.0);

    setup(124.0, 0.0);
    play();
    run_s(10.0);
    {
        static const double BPM[3] = {133.0, 97.0, 124.0};
        static const char *const WHAT[3] = {"tempo 124 -> 133 BPM: no restart, back on the beat", "tempo 133 -> 97 BPM: the same",
                                            "tempo 97 -> 124 BPM: the same"};
        for (i = 0; i < 3u; i++) {
            run_s(3.37);
            sess_tempo(BPM[i]);                      /* the DJ changes tempo; the line comes 20 ms later */
            run_s(0.02);
            publish();
            hits_reset();
            run_s(0.5);
            printf("     the half second after it: %.2f to %.2f ms (the line 20 ms late)\n", ms(err_min), ms(err_max));
            hits_reset();
            run_s(8.0);
            report(WHAT[i], !restarts && on_beat(0));
        }
    }

    {
        static const double NUDGE[3] = {0.05, -0.05, 0.5};
        static const char *const WHAT[3] = {"nudge +0.05 beat: caught up at once, no restart, on the beat",
                                            "nudge -0.05 beat: held until the session is there, no restart, on the beat",
                                            "nudge +0.5 beat: the pattern again from the next bar, on the beat"};
        for (i = 0; i < 3u; i++) {
            setup(124.0, 0.0);
            play();
            run_s(10.0);
            s_ub0 += NUDGE[i] * 1.0e6;               /* the session's beat moved (the DJ's sync, a new lead deck) */
            publish();
            run_s(2.5);                              /* (+0.5: at most a bar of 1.9 s to the restart) */
            hits_reset();
            run_s(8.0);
            report(WHAT[i], restarts == (i == 2u) && on_beat(0));
        }
    }

    setup(124.0, 0.0);
    lkf_ofs_ticks = 20 * 1000 * (int32_t)FM1_TICKS_PER_US;
    play();
    run_s(20.0);
    report("OFS +20 ms: every step 20 ms after its beat", !restarts && on_beat(20.0 * FS / 1000.0));
    setup(124.0, 0.0);
    lkf_ofs_ticks = -20 * 1000 * (int32_t)FM1_TICKS_PER_US;
    play();
    run_s(20.0);
    report("OFS -20 ms: every step 20 ms before its beat", !restarts && on_beat(-20.0 * FS / 1000.0));

    {
        static const double BPM[3] = {60.0, 174.0, 200.0};
        for (i = 0; i < 3u; i++) {
            char what[80];
            setup(BPM[i], 2.9);
            play();
            run_s(60.0);
            snprintf(what, sizeof what, "%.0f BPM, 1 min: on the beat", BPM[i]);
            report(what, on_beat(0) && !restarts);
        }
    }

    setup(124.0, 1.3);                               /* CLK LINK switching by itself (seq.c clk_mode) */
    lkf_peer = 0;                                    /* no peer: the own clock */
    render_half();
    check("the peer gone while stopped: the own clock, BPM the session's 124", clk_eff == 0u && song.g[G_BPM] == 124 &&
          !song.playing, "clock %.0f, BPM %.0f", (double)clk_eff, (double)song.g[G_BPM]);
    song.g[G_BPM] = 100;
    play();
    run_s(0.05);
    check("CLK LINK, no peer: the own clock, PLAY at once", clk_eff == 0u && !lkf.wait && N0 >= 1u && !clk_follows(),
          "clock %.0f, %.0f steps", (double)clk_eff, N0);
    hits_reset();
    run_s(60.0);
    check("no peer: the project's tempo, 100 BPM for 1 min", abs((int)N0 - 400) <= 1, "%.0f steps, %.0f expected", N0,
          400.0);
    lkf_peer = 1;                                    /* the DJ found while the own clock plays (its next bar 1.3 s on) */
    hits_reset();
    run_s(1.0);
    check("a peer found while playing: the steps run on until the session's bar", N0 >= 6u && lkf.wait && lkf.hand &&
          song.playing, "%.0f steps in 1 s, waiting %.0f", N0, lkf.wait);
    run_s(1.0);
    restarts = 0;
    hits_reset();
    run_s(20.0);
    report("a peer found while playing: from the session's next bar on its beat, 124 BPM", on_beat(0) && !restarts &&
           clk_eff == CLK_LINK && clk_follows());
    lkf_peer = 0;                                    /* the DJ gone while playing */
    hits_reset();
    run_s(0.1);
    check("the peer gone while playing: the own clock at once, BPM the session's 124, still playing", clk_eff == 0u &&
          song.g[G_BPM] == 124 && song.playing && !clk_follows(), "clock %.0f, BPM %.0f", (double)clk_eff,
          (double)song.g[G_BPM]);
    run_s(9.9);
    printf("     after the peer: %.2f to %.2f ms off the session's beat, %u steps, %u off the bar's place\n", ms(err_min),
           ms(err_max), N0, wrong_step);
    check("the steps run on without a jump: 10 s at 124 BPM", N0 >= 82u && N0 <= 83u && !wrong_step && !restarts &&
          err_min > -3.0 * FS / 1000.0 - CTL && err_max < 3.0 * FS / 1000.0, "%.0f steps, %.0f expected 82..83", N0,
          10.0 * 124.0 / 60.0 * 4.0);
    {
        int16_t was = song.g[G_BPM];
        song.g[G_BPM] = 100;                         /* the BPM knob works again */
        hits_reset();
        run_s(60.0);
        check("after the peer: the BPM knob's tempo, 100 BPM for 1 min", abs((int)N0 - 400) <= 1, "%.0f steps, %.0f "
              "expected", N0, 400.0);
        song.g[G_BPM] = was;
    }
    transport_req = 2;
    run_s(0.1);
    check("STOP with no peer: the own clock again", clk_eff == 0u && !song.playing && !clk_follows(), "clock %.0f, "
          "playing %.0f", (double)clk_eff, (double)song.playing);
    lkf_peer = 1;
    run_s(0.1);
    check("stopped, a peer found: CLK LINK follows it again", clk_eff == CLK_LINK && clk_follows(), "clock %.0f, %.0f",
          (double)clk_eff, 0);

    printf(fails ? "link_follow_test: %d FAILED\n" : "link_follow_test: all passed\n", fails);
    return fails != 0;
}
