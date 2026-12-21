/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 TomhNZ (hortator-link) */
/* The radio on the host, for firmware/wifi/net.c in the host tests (tests/ui_host.h, tests/sim_host.h include it right
 * before net.c). fake_wifi.h is fm1-base's host/wifi_fake/fm1_wifi.h: the MAC's calls, a frame sent goes to fm1_fake_tx,
 * one received comes from fm1_fake_rx. The radio's start is a count. Without flash (FELUCCA_FLASH 0) the record is
 * never found and never kept. tests/net/air.h is a WPA2 access point on that air, for tests/net_test.c. */
#define NET_HOST 1
#include "fake_wifi.h"
static uint32_t fm1_rf_cal_on, host_rf_starts;
static void fm1_ble_rf_init(const uint8_t *x106, const uint8_t *x107, const uint8_t *x108, const uint8_t *x187)
{
    (void)x106, (void)x107, (void)x108, (void)x187;
    host_rf_starts++;
}
static uint32_t host_rng = 2463534242u;
static uint32_t fm1_ble_rng32(void)              /* (xorshift32: the same bytes every run) */
{
    host_rng ^= host_rng << 13;
    host_rng ^= host_rng >> 17;
    host_rng ^= host_rng << 5;
    return host_rng;
}
static void audio_silence(void) {}
#if !FELUCCA_FLASH
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t f) { (void)f; }
static uint8_t flash_ok;
#define OBJ_UPRESET0 0u
static int st_load(uint32_t obj, void *dst, uint32_t max) { (void)obj, (void)dst, (void)max; return -1; }
static int st_save(uint32_t obj, const void *src, uint32_t len) { (void)obj, (void)src, (void)len; return -1; }
static int st_read(uint32_t off, void *dst, uint32_t n) { (void)off, (void)dst, (void)n; return -1; }
#endif
