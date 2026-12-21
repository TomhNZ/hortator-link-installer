/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FM-1 drum machine (Felucca fork): one compilation unit (the HAL is header-only). Order matters. */
#include <stdint.h>
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_input.h"
#include "fm1_timer.h"
#include "fm1_audio.h"
#include "fm1_adc.h"
#include "fm1_lcd_hw.h"
#include "felucca_tables.h"

#include "libc.c"
#include "lcd.c"
#include "gfx.c"
#include "core.h"
#include "dsp.c"
#include "comp.c"           /* Streams compressor (M3) */
#include "eng_sample.c"      /* ADPCM decoder + user sample slots */
#include "dmodels.c"         /* drum models */
#include "presets.c"         /* presets: the factory banks, the user bank, load / step */
#include "params.c"
#include "reson.c"          /* RESON: the per-track resonator insert */
#include "filter.c"          /* FILTER: the per-track filter (fx.c mix_part) */
#include "lfo.c"            /* LFOs (two per track) */
#include "drum_core.c"       /* 8 drum tracks */
#include "slicer.c"          /* per-track SLICER insert, used by fx.c */
#include "fx.c"
#ifndef FELUCCA_OTA
#define FELUCCA_OTA 1            /* M-UPGRADE update entry; needs FELUCCA_FLASH */
#endif
#ifndef FELUCCA_OTA_DRYRUN
#define FELUCCA_OTA_DRYRUN 0     /* 1 = stage, ask "success", then undo: no record, no reset */
#endif
#ifndef FELUCCA_ID
#define FELUCCA_ID "FM-1_900"    /* package identity (build.py: the .fwsc marker string) */
#endif
#ifndef FELUCCA_CDC
#define FELUCCA_CDC 1            /* USB CDC-ACM serial console */
#endif
#ifndef FELUCCA_UAC
#define FELUCCA_UAC 1            /* USB audio input: the master output, 16-bit stereo 44.1 kHz (usb_app.c) */
#endif
static void uac_stream(uint32_t alt) __attribute__((noinline));   /* out of line, as in the baseline's build, so H2
                                                     * compares its machine code (inlined, it had no copy to compare) */
#include "usb_app.c"         /* upstream 1.0's USB driver (frozen; the update loader keeps usb.c) */
#include "grids.c"           /* Grids pattern engine (M2) */
#if FELUCCA_OTA && __has_include("editor_backup.c")
#define ED_RESTORE_LOCK 1          /* seq.c / ui.c refuse the device's own edits while the editor restores (ed_restoring) */
#endif
#include "seq.c"
#include "bench.c"           /* BENCH: the performance cases (console `bench`) */
#include "audio.c"
#include "enc.c"           /* the knobs: upstream 1.1.5's decoder (#126) on the scan's frames (led_dim.c hook) */
#include "panel.c"
#include "net.h"                    /* the NETWORK page's view of net.c */
#include "pages.c"
#include "ui.c"
#include "ui_draw.c"
#include "ui_menu.c"
#include "ui_input.c"
#ifndef FELUCCA_FLASH
#define FELUCCA_FLASH 1          /* flash driver + storage.c */
#endif
#if FELUCCA_OTA && !FELUCCA_FLASH
#error "FELUCCA_OTA needs FELUCCA_FLASH"
#endif
#if FELUCCA_FLASH
#include "fm1_flash.h"
static uint8_t flash_ok;                 /* JEDEC id matched at boot (persist_boot) */
static int st_read(uint32_t off, void *dst, uint32_t n)   /* 256-byte IRQ-off windows: audio keeps up */
{
    uint8_t *d = dst;
    while (n) {
        uint32_t k = n > 256u ? 256u : n, f = irq_save();
        int rc = FL_FAR(fl_read_ram)(off, d, k);
        irq_restore(f);
        if (rc)
            return rc;
        off += k;
        d += k;
        n -= k;
    }
    return 0;
}
static void audio_silence(void)                 /* IRQs off: the DMA would loop stale audio (buzz) */
{
    uint32_t i;
    for (i = 0; i < sizeof abuf / sizeof abuf[0]; i++)
        abuf[i] = 0;
}
/* always inlined: st_save keeps it inline as upstream's (H2, check_erase_order) now that project.c's USR3 clamp calls
 * it too */
__attribute__((always_inline)) static inline int st_erase(uint32_t off)
{
    uint32_t took, f;
    int rc;
    if (!FL_STORE_OK(off, 0x1000u))
        return -8;
    f = irq_save();
    audio_silence();
    rc = FL_FAR(fl_erase4k_ram)(off, &took);
    irq_restore(f);
    return rc;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    if (!FL_STORE_OK(off, n))
        return -8;
    return fl_write(off, src, n);
}
#include "storage.c"
#endif
#include "project.c"
#include "net.c"                    /* Wi-Fi: the station (firmware/wifi), the radio's start (firmware/radio) */
#include "ui_net.c"                 /* the NETWORK page */
#if FELUCCA_OTA
#include "ota.c"
static uint32_t ota_now_ms(void) { return fm1_ms; }
static void ota_idle(void) { fm1_wdt_feed(); }
static int ota_in_area(uint32_t off, uint32_t n) { return FL_IN(off, n, OTA_AREA, OTA_AREA + OTA_AREA_LEN); }
static int ota_erase(uint32_t off)
{
    uint32_t took;
    if (!ota_in_area(off, 0x1000u) || (off & 0xFFFu))
        return -8;
    audio_silence();
    return fl_erase4k(off, &took);
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!ota_in_area(off, n))
        return -8;
    return fl_write(off, p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n) { return st_read(off, p, n); }
static void ota_show(uint32_t step, int32_t code)
{
    static const char *const STEP[] = {"", "PACKAGE", "CHECK HEAD", "LOADER", "CONFIRM", "RESTART"};
    char b[24];
    lcd_fill(0, 0, 240, 240, C_BG);
    draw_text_box(0, 92, 240, &FONT_S, "UPDATE", C_INK, 1);
    if (step < 9u) {
        draw_text_box(0, 124, 240, &FONT_S, STEP[step < 6u ? step : 0], C_INK, 1);
        return;
    }
    if (code == 1)
        str_cpy(b, "DRY RUN OK", sizeof b);
    else {
        uint32_t k = 0, v = (uint32_t)-code;
        str_cpy(b, "FAILED  -", sizeof b);
        while (b[k])
            k++;
        if (v >= 10u)
            b[k++] = (char)('0' + v / 10u);
        b[k++] = (char)('0' + v % 10u);
        b[k] = 0;
    }
    draw_text_box(0, 124, 240, &FONT_S, b, C_INK, 1);
    fm1_delay_ms(1500);
}
static void ota_commit(const uint8_t *parm)
{
    bootguard.pending = 0;                              /* intentional reset */
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);                             /* record into RAM, core reset (fm1_sys.h) */
}
#endif
#if FELUCCA_OTA
/* the web editor (Hortator editor protocol 1, web/EDITOR_PROTOCOL.md): main.c calls ed_service() every pass and in its
 * 15 ms wait. The optional parts plug in when present (editor_proto.h: ED_HAS_BACKUP / ED_HAS_PATTERN), the core last.
 */
#include "editor_proto.h"
#if __has_include("editor_backup.c")
#include "editor_backup.c"           /* BACKUP_LIST / GET, RESTORE */
#endif
#if __has_include("editor_pattern.c")
#include "editor_pattern.c"          /* STEPS, LOCKS, CUE, SAVE, NAMES / PRESET_LOAD */
#endif
#if __has_include("editor_sample.c")
#include "editor_sample.c"           /* SMP_INFO .. SMP_RENAME: the user sample slots */
#endif
#include "editor.c"                  /* framing, INFO .. WATCH, TEXT, pushes, the update-silence rule */
#endif
#if FELUCCA_CDC
#include "console.c"
#endif
#include "main.c"
