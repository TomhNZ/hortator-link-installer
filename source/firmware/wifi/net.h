/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 TomhNZ */
/* net.c's calls for the UI (the unity build: the UI's files come before net.c). */
#ifndef NET_H
#define NET_H
#include "wifi_nets.h"
static void net_poll(void);
static void net_scanning(int on);
static void net_page_open(void);                     /* ui_net.c: MENU's NETWORK page */
static void net_page_input(uint32_t pressed);
static void net_page_join(const char *pass);
static void draw_net(void);
static int net_icon(void);                           /* the top bar's Wi-Fi: -1 off; 0 on, not joined; 1..3 bars */
enum { NL_OFF, NL_WAIT, NL_ALONE, NL_PEERS };       /* net_link.c: Link with CLK LINK */
static int net_link_state(void);                     /* NL_*: not CLK LINK; no network yet; its own session; peers */
static uint32_t net_link_peers(void);
static int32_t net_link_bpm10(void);                 /* the tempo the steps follow, BPM x 10 (0: none) */
static int32_t net_link_ofs(void);                   /* GLOBAL OFS, ms */
static void net_link_set_ofs(int32_t ms);
#endif
