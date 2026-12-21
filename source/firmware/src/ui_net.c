/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 TomhNZ */
/* NETWORK (hortator-link; MENU's row, ui.menu 3): Wi-Fi on the FM-1 (net.c).
 *   row 0         WI-FI ON / OFF (OCT+ or KNOB 1). ON joins the saved networks by themselves.
 *   the status    what the station does; joined: the network and the address.
 *   the list      the networks heard, strongest first, then the saved ones not heard. OCT+ joins: a saved one at once,
 *                 a new one after its password (ui_name.c PASSWORD). REC forgets a saved one. Only WPA2 networks join.
 * While the page is open and nothing is joined, the station scans again and again (net_scanning). SELECT moves, OCT-
 * goes back to MENU. */
#define NP_ROWS 8u                                   /* the list's rows shown */
static struct {
    uint8_t sel, top;                                /* the cursor (0 the WI-FI row, 1.. the list); the first row shown */
    uint8_t len;                                     /* the network chosen for a password */
    uint8_t ssid[WN_SSID_MAX];
    uint32_t sig;
} np;

/* the list's entry i: the networks heard, then the saved ones not heard -> 0 none */
typedef struct {
    const uint8_t *ssid;
    uint8_t len, sec, heard;
    int8_t rssi;
    int8_t saved;                                    /* the saved slot, -1 none */
} np_ent_t;
static int np_saved_slot(const uint8_t *ssid, uint32_t len)
{
    int i;
    for (i = 0; net_saved(i); i++)
        if (net_saved(i)->ssid_len == len && !memcmp(net_saved(i)->ssid, ssid, len))
            return i;
    return -1;
}
static int np_heard(const uint8_t *ssid, uint32_t len)
{
    int i;
    for (i = 0; net_found(i); i++)
        if (net_found(i)->ssid_len == len && !memcmp(net_found(i)->ssid, ssid, len))
            return 1;
    return 0;
}
static int np_ent(uint32_t i, np_ent_t *e)
{
    const struct wn_ap *a;
    int k;
    for (k = 0; (a = net_found(k)) != 0; k++) {
        if (!a->ssid_len)
            continue;                                /* (hidden networks: no name to join) */
        if (!i--) {
            e->ssid = a->ssid, e->len = a->ssid_len, e->sec = a->sec, e->heard = 1, e->rssi = a->rssi;
            e->saved = (int8_t)np_saved_slot(a->ssid, a->ssid_len);
            return 1;
        }
    }
    for (k = 0; net_saved(k); k++) {
        const struct wn_net *n = net_saved(k);
        if (np_heard(n->ssid, n->ssid_len))
            continue;
        if (!i--) {
            e->ssid = n->ssid, e->len = n->ssid_len, e->sec = WN_SEC_PSK, e->heard = 0, e->rssi = 0;
            e->saved = (int8_t)k;
            return 1;
        }
    }
    return 0;
}
static uint32_t np_count(void)
{
    np_ent_t e;
    uint32_t n = 0;
    while (np_ent(n, &e))
        n++;
    return n;
}

static void net_page_open(void)                      /* MENU's NETWORK */
{
    np.sel = np.top = 0;
    np.sig = 0;
    net_scanning(1);
    ui.menu = 3;
    ui.force = 1;
}
static void net_page_close(void)                     /* back to MENU */
{
    net_scanning(0);
    ui.menu = 1;
    ui.force = 1;
}
static void net_page_join(const char *pass)          /* PASSWORD's OCT+ */
{
    int r = net_join(np.ssid, np.len, pass);
    if (r == -3)
        ui_message("RADIO STARTING, TRY AGAIN");
    else if (r)
        ui_message("WI-FI IS OFF");
}
static void np_choose(const np_ent_t *e)             /* OCT+ on a network */
{
    if (!net_on()) {
        ui_message("WI-FI IS OFF");
    } else if (e->saved >= 0) {
        if (net_join(e->ssid, e->len, 0) == -3)
            ui_message("RADIO STARTING, TRY AGAIN");
    } else if (e->sec != WN_SEC_PSK) {
        ui_message(e->sec == WN_SEC_OPEN ? "OPEN NETWORKS: NOT SUPPORTED" : "WPA2 NETWORKS ONLY");
    } else {
        memcpy(np.ssid, e->ssid, e->len);
        np.len = e->len;
        name_pass();                                 /* (ui_name.c: OCT+ there calls net_page_join) */
    }
}
static void net_page_input(uint32_t pressed)
{
    int32_t s, n = (int32_t)np_count();
    np_ent_t e;
    if ((pressed >> panel.btn[B_OCTDN]) & 1u) {
        net_page_close();
        return;
    }
    if ((s = panel_enc(EN_SELECT)) != 0)
        np.sel = (uint8_t)clamp((int32_t)np.sel + s, 0, n);
    if (np.sel > n)
        np.sel = (uint8_t)n;                         /* (the list got shorter) */
    if (np.sel && np.sel - 1u < np.top)
        np.top = (uint8_t)(np.sel - 1u);
    else if (np.sel > np.top + NP_ROWS)
        np.top = (uint8_t)(np.sel - NP_ROWS);
    s = panel_enc(EN_K1);
    if (!np.sel && (s || ((pressed >> panel.btn[B_OCTUP]) & 1u)))
        net_set(s > 0 ? 1 : s < 0 ? 0 : !net_on());
    else if (np.sel && ((pressed >> panel.btn[B_OCTUP]) & 1u) && np_ent(np.sel - 1u, &e))
        np_choose(&e);
    else if (np.sel && ((pressed >> panel.btn[B_REC]) & 1u) && np_ent(np.sel - 1u, &e) && e.saved >= 0) {
        net_forget(e.saved);
        ui_message("FORGOTTEN");
    }
}

/* the status: what the station does, in one or two lines */
static void np_status(char *a, char *b, uint32_t n)
{
    static const char *const WHY[] = {"", "RADIO DID NOT START", "NOT FOUND", "NO ANSWER", "NOT LET IN",
                                      "HANDSHAKE FAILED", "WRONG PASSWORD?", "NETWORK LOST"};
    const struct wn_ap *j = net_joining();
    uint32_t ip = net_addr(), k;
    int f;
    b[0] = 0;
    switch (net_state()) {
    case NET_OFF: str_cpy(a, "OFF", n); break;
    case NET_HELD: str_cpy(a, "OFF: A RADIO START FAILED", n); break;
    case NET_STARTING: str_cpy(a, "STARTING THE RADIO", n); break;
    case NET_ON: str_cpy(a, wc.st == WC_SCAN ? "SCANNING" : "READY", n); break;
    case NET_JOINING: str_cpy(a, "JOINING", n); break;
    case NET_ADDRESS: str_cpy(a, "GETTING AN ADDRESS", n); break;
    case NET_UP:
        str_cpy(a, "JOINED", n);
        for (k = 0; k < 4u; k++) {                   /* the address, dotted */
            fmt_int(b + str_len(b), (int32_t)(ip >> (24u - 8u * k) & 0xFFu));
            if (k < 3u)
                str_cpy(b + str_len(b), ".", 2);
        }
        if (net_link_state() >= NL_ALONE) {          /* CLK LINK: the session's peers in the network's place (the list
                                                      * below marks it JOINED) */
            k = net_link_peers();
            str_cpy(a, k ? "LINK " : "LINK NO PEERS", n);
            if (k) {
                fmt_int(a + str_len(a), (int32_t)k);
                str_cpy(a + str_len(a), k == 1u ? " PEER" : " PEERS", n - str_len(a));
            }
            return;
        }
        break;
    default:
        f = net_fail();
        str_cpy(a, f < 0 ? "NO ADDRESS" : f < (int)(sizeof WHY / sizeof *WHY) ? WHY[f] : "FAILED", n);
        break;
    }
    if (j && net_state() != NET_UP) {                /* the network being joined */
        k = j->ssid_len < n - 1u ? j->ssid_len : n - 1u;
        memcpy(b, j->ssid, k);
        b[k] = 0;
    } else if (j) {
        str_cpy(a + str_len(a), " ", n - str_len(a));
        k = str_len(a);
        memcpy(a + k, j->ssid, j->ssid_len < n - 1u - k ? j->ssid_len : n - 1u - k);
        a[k + (j->ssid_len < n - 1u - k ? j->ssid_len : n - 1u - k)] = 0;
    }
}

static void draw_net(void)
{
    char a[40], b[40], r[12];
    uint32_t i, pass, n = np_count();
    np_ent_t e;
    uint32_t sig = 2166136261u;
    np_status(a, b, sizeof a);
    sig = str_hash(sig, a) + str_hash(7u, b) * 3u + np.sel * 131u + np.top * 977u + n * 7919u + net_scans() * 104729u +
          (uint32_t)net_on() * 15485863u + (uint32_t)(net_joined_slot() + 1) * 49979687u;
    if (!ui.force && sig == np.sig)
        return;
    np.sig = sig;
    ui.force = 1;
    draw_head();
    for (pass = 0; pass < 2u; pass++) {              /* the canvas holds 124 rows: two bands, screen rows 16..239 */
        uint32_t y0 = H_HEAD + pass * 124u, h = pass ? 240u - H_HEAD - 124u : 124u;
        cv_begin_at(240, h, y0, C_BG);
        cv_oy = -(int32_t)y0;
        cv_rect(0, (int32_t)y0, 1, (int32_t)h, C_EDGE);
        cv_rect(239, (int32_t)y0, 1, (int32_t)h, C_EDGE);
        cv_rect(0, 239, 240, 1, C_EDGE);
        cv_popup(6, 30, 228, 184, "NETWORK", C_INK, C_BG);
        list_row(10, 225, 40, "WI-FI", net_on() ? "ON" : "OFF", np.sel == 0u);
        md_text(14, 56, &MD_F3, 2, a, C_INK);
        md_text(14, 70, &MD_F3, 2, b, C_INK);
        cv_rect(10, 84, 216, 1, C_INK);
        for (i = 0; i < NP_ROWS && np_ent(np.top + i, &e); i++) {
            char l[WN_SSID_MAX + 1u], f[24];
            int32_t y = 90 + 14 * (int32_t)i;
            memcpy(l, e.ssid, e.len);
            l[e.len] = 0;
            md_fit(f, l, sizeof f, 150);
            if (e.saved >= 0 && e.saved == net_joined_slot() && net_state() == NET_UP)
                str_cpy(r, "JOINED", sizeof r);
            else if (e.saved >= 0)
                str_cpy(r, e.heard ? "SAVED" : "NOT HEARD", sizeof r);
            else if (e.sec != WN_SEC_PSK)
                str_cpy(r, e.sec == WN_SEC_OPEN ? "OPEN" : "NOT WPA2", sizeof r);
            else
                fmt_int(r, e.rssi);
            list_row(10, 225, y, f, r, np.top + i + 1u == np.sel);
        }
        if (!n)
            md_text(14, 90, &MD_F3, 2, net_on() ? "NO NETWORKS YET" : "WI-FI IS OFF", C_INK);
        i = (uint32_t)cv_keycap(12, (int32_t)MENU_HY, "OCT+", np.sel ? "JOIN" : "ON/OFF", C_INK);
        i = (uint32_t)cv_keycap((int32_t)i + 8, (int32_t)MENU_HY, "OCT-", "BACK", C_INK);
        if (np.sel && np_ent(np.sel - 1u, &e) && e.saved >= 0)
            cv_keycap((int32_t)i + 8, (int32_t)MENU_HY, "REC", "FORGET", C_INK);
        cv_oy = 0;
        cv_blit(0, y0);
    }
    ui.force = 0;
}
