#!/usr/bin/env python3
"""Historical: first Radar SAS/RHMI file was generated from Light Control.

speeduntrap_rhmi.c is now maintained by hand (GPS DID, range, ZBE). Do not overwrite it
with this script.
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
LIGHT_CONTROL = Path(r"C:\Users\TR0N\Desktop\HU\git\ConnectedDrive\output\id4_light_control.c")

CDS_BLOCK = r'''
static int g_net_quiet;

static int decode_string(const unsigned char *p, uint32_t len, uint32_t off,
                         char *out, int cap, uint32_t *next) {
    int64_t slen;
    uint32_t cur;
    if (!out || cap < 1 || off >= len)
        return -1;
    out[0] = '\0';
    if (p[off] == TC_EMPTY_STRING || p[off] == TC_NULL) {
        *next = off + 1;
        return p[off] == TC_EMPTY_STRING ? 0 : -1;
    }
    if (p[off] != TC_STRING)
        return -1;
    if (decode_int(p, len, off + 1, &slen, &cur) < 0)
        return -1;
    if (slen < 0 || cur + (uint32_t)slen > len)
        return -1;
    if (slen >= cap)
        slen = cap - 1;
    memcpy(out, p + cur, (size_t)slen);
    out[slen] = '\0';
    *next = cur + (uint32_t)slen;
    return 0;
}

static int cds_json_num(const char *json, const char *key, double *out) {
    char pat[48];
    const char *p;
    char *end;
    if (!json || !key || !out)
        return -1;
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    p = strstr(json, pat);
    if (!p)
        return -1;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p == '"')
        return -1;
    *out = strtod(p, &end);
    if (end == p)
        return -1;
    return 0;
}

/* HmiMain3D sends cds_onPropertyChangedEvent as a two-way Etch call.
 * libetch auto-replies; we must send a void _result or the session dies. */
static int send_void_reply(uint32_t result_hash, int64_t in_reply_to) {
    BWriter *irt, *mid, *m;
    DictEntry f[2];
    int rc, old_q;
    g_msg_id++;
    irt = bwriter_new(16);
    bwriter_add_int(irt, in_reply_to);
    mid = bwriter_new(16);
    bwriter_add_int(mid, g_msg_id);
    f[0].key = H_IN_REPLY_TO;
    f[0].val = irt;
    f[1].key = H_MESSAGE_ID;
    f[1].val = mid;
    m = build_message(result_hash, f, 2);
    old_q = g_net_quiet;
    g_net_quiet = 1;
    rc = send_frame(g_sock, m);
    g_net_quiet = old_q;
    bwriter_free(m);
    bwriter_free(irt);
    bwriter_free(mid);
    return rc;
}

static void cds_ack_if_call(const unsigned char *rx, uint32_t rx_len) {
    int64_t mid = -1;
    uint32_t next = 0;
    long off;
    if (frame_reply_to(rx, rx_len) >= 0)
        return;
    off = find_field(rx, rx_len, H_MESSAGE_ID);
    if (off < 0 || decode_int(rx, rx_len, (uint32_t)off, &mid, &next) != 0 || mid < 0)
        return;
    if (send_void_reply(H_CDS_ON_PROP_RES, mid) != 0)
        LOGE("CDS void _result for msg %lld failed", (long long)mid);
}

static int handle_cds_frame(const unsigned char *rx, uint32_t rx_len) {
    int64_t th = -1;
    uint32_t next = 0;
    long off;
    char name[80], ident[64], val[256];
    double n;
    if (decode_int(rx, rx_len, 1, &th, &next) != 0)
        return 0;
    if ((uint32_t)th != H_CDS_ON_PROP)
        return 0;
    cds_ack_if_call(rx, rx_len);
    name[0] = ident[0] = val[0] = '\0';
    off = find_field(rx, rx_len, etch_hash("propertyName"));
    if (off >= 0)
        (void)decode_string(rx, rx_len, (uint32_t)off, name, (int)sizeof(name), &next);
    off = find_field(rx, rx_len, H_IDENT);
    if (off >= 0)
        (void)decode_string(rx, rx_len, (uint32_t)off, ident, (int)sizeof(ident), &next);
    off = find_field(rx, rx_len, etch_hash("propertyValue"));
    if (off >= 0)
        (void)decode_string(rx, rx_len, (uint32_t)off, val, (int)sizeof(val), &next);
    if (strstr(val, "\"error\""))
        return 1;
    if (strcmp(ident, "spd") == 0 || strcmp(name, "driving.speedActual") == 0) {
        if (cds_json_num(val, "speedActual", &n) == 0)
            radar_set_speed_kmh(n);
        return 1;
    }
    return 1;
}

static int cds_subscribe(const char *prop, const char *ident, int interval_ms) {
    int rc;
    BWriter *pn, *id, *iv, *m;
    DictEntry f[5];
    if (g_cds < 0 || !g_cds_h_val)
        return -1;
    g_msg_id++;
    g_msg_id_val->size = 0;
    bwriter_add_int(g_msg_id_val, g_msg_id);
    pn = bwriter_new(80);  bwriter_add_string(pn, prop);
    id = bwriter_new(16);  bwriter_add_string(id, ident);
    iv = bwriter_new(16);  bwriter_add_int(iv, interval_ms);
    f[0].key = H_MESSAGE_ID;                    f[0].val = g_msg_id_val;
    f[1].key = H_HANDLE;                        f[1].val = g_cds_h_val;
    f[2].key = etch_hash("propertyName");       f[2].val = pn;
    f[3].key = H_IDENT;                         f[3].val = id;
    f[4].key = etch_hash("intervalLimit");      f[4].val = iv;
    m = build_message(H_CDS_ADD_PROP, f, 5);
    rc = send_frame(g_sock, m);
    bwriter_free(m);
    bwriter_free(pn);
    bwriter_free(id);
    bwriter_free(iv);
    if (rc < 0)
        return -1;
    rc = wait_reply(g_sock, g_msg_id, NULL, 0);
    if (rc == 1) {
        LOGOK("CDS subscribe %s (%d ms)", prop, interval_ms);
        return 0;
    }
    LOGE("CDS subscribe %s failed (rc=%d)", prop, rc);
    return -1;
}

static int cds_start(void) {
    int64_t h = -1;
    int rc;
    BWriter *uuid, *m;
    DictEntry f[2];
    g_msg_id++;
    g_msg_id_val->size = 0;
    bwriter_add_int(g_msg_id_val, g_msg_id);
    uuid = bwriter_new(80);
    bwriter_add_string(uuid, RADAR_APP_ID);
    f[0].key = H_MESSAGE_ID;
    f[0].val = g_msg_id_val;
    f[1].key = etch_hash("appUuid");
    f[1].val = uuid;
    m = build_message(H_CDS_CREATE, f, 2);
    rc = send_frame(g_sock, m);
    bwriter_free(m);
    bwriter_free(uuid);
    if (rc < 0)
        return -1;
    rc = wait_reply(g_sock, g_msg_id, &h, 1);
    if (rc != 1 || h < 0 || h == -9999) {
        LOGE("cds_create failed (rc=%d handle=%lld) — speed from radar/speed.txt",
             rc, (long long)h);
        return -1;
    }
    g_cds = (long)h;
    if (g_cds_h_val)
        bwriter_free(g_cds_h_val);
    g_cds_h_val = bwriter_new(16);
    bwriter_add_int(g_cds_h_val, g_cds);
    LOGOK("cds_create handle=%ld", g_cds);
    (void)cds_subscribe("driving.speedActual", "spd", 0);
    return 0;
}

'''

POPUP_FUNCS = r'''
static int popup_set(int on) {
    radar_set_popup(on);
    rhmi_set_bool(RADAR_MODEL_CHECKBOX, radar_popup_enabled());
    rhmi_set_string(RADAR_MODEL_STATUS, radar_status_line());
    LOGOK("popup %s", radar_popup_enabled() ? "ON" : "OFF");
    return 0;
}

static void popup_keepalive(void) {
    static char last[80];
    const char *st;
    radar_tick();
    st = radar_status_line();
    if (strcmp(st, last) != 0) {
        snprintf(last, sizeof(last), "%s", st);
        rhmi_set_string(RADAR_MODEL_STATUS, st);
        rhmi_set_bool(RADAR_MODEL_CHECKBOX, radar_popup_enabled());
    }
}

'''


def cut(src: str, start: str, end: str) -> str:
    a = src.find(start)
    b = src.find(end)
    if a < 0 or b < 0 or b < a:
        raise SystemExit(f"cut markers missing: {start[:40]!r} .. {end[:40]!r}")
    return src[:a] + src[b:]


def replace_once(src: str, old: str, new: str) -> str:
    if old not in src:
        raise SystemExit(f"missing snippet: {old[:80]!r}")
    return src.replace(old, new, 1)


def main() -> None:
    src = LIGHT_CONTROL.read_text(encoding="utf-8")
    src = src.replace(
        "static BWriter *g_msg_id_val;\nstatic BWriter *g_h_val;\n",
        "static BWriter *g_msg_id_val;\nstatic BWriter *g_h_val;\nstatic BWriter *g_cds_h_val;\n",
        1,
    )

    src = src.replace(
        """/*
 * id4_light_control.c
 *
 * ConnectedDrive "Light Control" — Killswitch Engage checkbox.
 * Same SAS/RHMI knock as Hello World. UDS to FEM 0x40 and REM 0x72
 * goes through ZGW HSFZ (dashboard_v6: 169.254.124.91:6801).
 *
 * Build: ntox86-gcc -O2 -Wall -o id4_light_control_x86 id4_light_control.c -lsocket
 */
""",
        """/*
 * speeduntrap_rhmi.c
 *
 * ConnectedDrive "Radar" — Popup on/off checkbox.
 * Same SAS/RHMI knock as Light Control. Overlay is WalControl + KD/EGL
 * (speeduntrap_display.c), not HmiMain3D Check Control.
 *
 * Build (QNX 6.5 ntox86-gcc):
 *   ntox86-gcc -O2 -Wall -o speeduntrap \\
 *     speeduntrap_rhmi.c speeduntrap_core.c speeduntrap_display.c \\
 *     -lsocket -lm -lEGL -lGLESv2 -lKD
 */
""",
    )

    src = src.replace('#include "light_control_assets.h"\n',
                      '#include "radar_assets.h"\n#include "speeduntrap.h"\n')

    src = src.replace(
        """#define LC_APP_ID            "me.wallace.rhmi.lightcontrol"
#define LC_ACTION_ENTRY      11
#define LC_ACTION_KILLSWITCH 13
#define LC_MODEL_STATUS      3
#define LC_MODEL_CHECKBOX    4

#define ZGW_IP              "169.254.124.91"
#define ZGW_PORT            6801
#define HSFZ_HEADER_LEN     6
#define HSFZ_CW_DIAG        0x01
#define HSFZ_CW_ACK         0x02
#define HSFZ_CW_ALIVE       0x12
#define HSFZ_SRC            0xF4
#define HSFZ_DST_FEM        0x40   /* FEM_BODY */
#define HSFZ_DST_REM        0x72   /* REM; 0x07 tried if 0x72 is silent */
""",
        """#define H_CDS_CREATE      0x3376152b
#define H_CDS_ADD_PROP    0x9f806ebd
#define H_CDS_ON_PROP     0xae0d3d69
#define H_CDS_ON_PROP_RES 0x0bae3b2c

#define RADAR_APP_ID         "me.wallace.rhmi.radar"
#define RADAR_ACTION_ENTRY   11
#define RADAR_ACTION_POPUP   13
#define RADAR_MODEL_STATUS   3
#define RADAR_MODEL_CHECKBOX 4
""",
    )

    src = src.replace(
        """static long g_handle = -1;
static uint32_t g_msg_id;
static int g_zgw = -1;
static int g_killswitch_on;
static int g_pending_action = -1;
static int g_uds_quiet; /* 1 = skip hex dumps (keepalive refresh) */
static unsigned char g_rem_dst; /* 0 = not found */
static int g_rem_use_2e;        /* 1 = WriteDID 2E, 0 = IOCBI 2F */

/* Exterior FEM digital lamps. Do NOT use 0xFE ALLE: that also hits
 * WBL/LCI/TMS interior channels and left Classic (orange) ambient stuck. */
static const unsigned char k_ext_lamps[] = {
    0x01, 0x02, /* AL   parking        */
    0x03, 0x04, /* TFL  DRL            */
    0x05, 0x06, /* SML  side marker    */
    0x07, 0x08, /* FL   low beam       */
    0x09, 0x0A, /* POL  high beam      */
    0x0B, 0x0C, /* NSW  fog            */
    0x0D, 0x0E, /* FRA_V indicators    */
    0x10, 0x11, /* FRA_Z side repeaters*/
    0x12, 0x13  /* BIX  bi-xenon       */
};
#define N_EXT_LAMPS ((int)(sizeof(k_ext_lamps) / sizeof(k_ext_lamps[0])))

/* REM_20 TAB_AUSGANG_LEUCHTEN / LAMPEN_AUSGANG — rear exterior only.
 * No 0xFE ALLE (table ends at 0x23; 0xFF is invalid). */
static const unsigned char k_rem_lamps[] = {
    0x14, 0x15, /* SL   tail           */
    0x16, 0x17, /* SL_2 trunk lid tail */
    0x18, 0x19, /* BL   brake          */
    0x1A, 0x1B, /* BFD  brake force    */
    0x1C, 0x1D, /* NSL  rear fog       */
    0x1E, 0x1F, /* RFS  reverse        */
    0x20, 0x21, /* FRA_H rear indicators */
    0x22,       /* KZL  plate          */
    0x23        /* BL_M CHMSL          */
};
#define N_REM_LAMPS ((int)(sizeof(k_rem_lamps) / sizeof(k_rem_lamps[0])))
""",
        """static long g_handle = -1;
static uint32_t g_msg_id;
static int g_pending_action = -1;
static long g_cds = -1;
static int handle_cds_frame(const unsigned char *rx, uint32_t rx_len);
""",
    )

    src = cut(
        src,
        "/* ---------------- HSFZ (dashboard_v6) + RHMI setData ---------------- */\n",
        "static int rhmi_set_bool(int model, int on) {",
    )

    src = cut(
        src,
        "static int killswitch_set(int on) {",
        "static int event_action_id(const unsigned char *rx, uint32_t rx_len) {",
    )
    src = src.replace(
        "static int event_action_id(const unsigned char *rx, uint32_t rx_len) {",
        POPUP_FUNCS + "static int event_action_id(const unsigned char *rx, uint32_t rx_len) {",
        1,
    )

    src = src.replace("LC_APP_ID", "RADAR_APP_ID")
    src = src.replace("LC_ACTION_ENTRY", "RADAR_ACTION_ENTRY")
    src = src.replace("LC_ACTION_KILLSWITCH", "RADAR_ACTION_POPUP")
    src = src.replace("LC_MODEL_STATUS", "RADAR_MODEL_STATUS")
    src = src.replace("LC_MODEL_CHECKBOX", "RADAR_MODEL_CHECKBOX")

    src = replace_once(
        src,
        """static void handle_ra_action(int aid) {
    if (aid == RADAR_ACTION_POPUP) {
        LOGI("checkbox raAction %d — toggle killswitch (currently %s)",
             aid, g_killswitch_on ? "ON" : "OFF");
        killswitch_set(!g_killswitch_on);
    } else if (aid == RADAR_ACTION_ENTRY) {
        LOGI("Light Control opened (raAction %d)", aid);
    }
}
""",
        """static void handle_ra_action(int aid) {
    if (aid == RADAR_ACTION_POPUP) {
        LOGI("checkbox raAction %d — toggle popup (currently %s)",
             aid, radar_popup_enabled() ? "ON" : "OFF");
        popup_set(!radar_popup_enabled());
    } else if (aid == RADAR_ACTION_ENTRY) {
        LOGI("Radar opened (raAction %d)", aid);
        rhmi_set_bool(RADAR_MODEL_CHECKBOX, radar_popup_enabled());
        rhmi_set_string(RADAR_MODEL_STATUS, radar_status_line());
    }
}
""",
    )

    src = replace_once(
        src,
        """                LOGI("queued raAction %d while waiting for msg #%u", g_pending_action, msg_id);
                free(rx);
                continue;
            }
        }
        LOGI("(async frame while waiting for msg #%u, type hash dump follows)", msg_id);
""",
        """                LOGI("queued raAction %d while waiting for msg #%u", g_pending_action, msg_id);
                free(rx);
                continue;
            }
            if (handle_cds_frame(rx, rx_len)) {
                free(rx);
                continue;
            }
        }
        LOGI("(async frame while waiting for msg #%u, type hash dump follows)", msg_id);
""",
    )

    src = replace_once(
        src,
        "/* ---------------- RSA-MD5 challenge signing ---------------- */",
        CDS_BLOCK + "/* ---------------- RSA-MD5 challenge signing ---------------- */",
    )

    src = src.replace(
        '        printf("  -> All good! \'Light Control\' is live in the\\n");\n'
        '        printf("     ConnectedDrive menu while this program runs.\\n");\n',
        '        printf("  -> All good! \'Radar\' is live in the\\n");\n'
        '        printf("     ConnectedDrive menu while this program runs.\\n");\n',
    )

    src = replace_once(
        src,
        """static void on_sigint(int sig) {
    const char msg[] = "\\n[+++] Ctrl+C: closing session, app will leave the menu.\\n";
    (void)sig;
    write(STDOUT_FILENO, msg, sizeof(msg) - 1);
    _exit(0);
}
""",
        """static void on_sigint(int sig) {
    const char msg[] = "\\n[+++] Ctrl+C: restoring HMI, leaving ConnectedDrive.\\n";
    (void)sig;
    write(STDOUT_FILENO, msg, sizeof(msg) - 1);
    radar_shutdown();
    _exit(0);
}
""",
    )

    src = replace_once(
        src,
        """    printf("==========================================================\\n");
    printf("  iDrive 4 ConnectedDrive LIGHT CONTROL\\n");
    printf("  SAS/RHMI @ 127.0.0.1:%d   ZGW HSFZ @ %s:%d FEM=0x%02X REM=0x%02X\\n",
           SAS_PORT, ZGW_IP, ZGW_PORT, HSFZ_DST_FEM, HSFZ_DST_REM);
    printf("  checkbox: Killswitch Engage  (exterior FEM+REM)\\n");
    printf("==========================================================\\n\\n");
""",
        """    printf("==========================================================\\n");
    printf("  iDrive 4 ConnectedDrive RADAR\\n");
    printf("  SAS/RHMI @ 127.0.0.1:%d   WalControl overlay, no HmiMain3D patch\\n",
           SAS_PORT);
    printf("  checkbox: Popup on/off\\n");
    printf("==========================================================\\n\\n");
""",
    )

    src = src.replace('mb[2] = bwriter_new(64); bwriter_add_string(mb[2], "Light Control");',
                      'mb[2] = bwriter_new(64); bwriter_add_string(mb[2], "Radar");')

    src = replace_once(
        src,
        """            if (i == 0)      { databuf = light_control_xml; datalen = light_control_xml_len; }
            else if (i == 1) { databuf = lc_texts_zip;      datalen = lc_texts_zip_len; }
            else             { databuf = images_zip;        datalen = images_zip_len; }
""",
        """            if (i == 0)      { databuf = radar_xml;         datalen = radar_xml_len; }
            else if (i == 1) { databuf = radar_texts_zip;   datalen = radar_texts_zip_len; }
            else             { databuf = images_zip;        datalen = images_zip_len; }
""",
    )

    src = src.replace("STAGE 6/8 - rhmi_addActionEventHandler (entry + killswitch)",
                      "STAGE 6/8 - rhmi_addActionEventHandler (entry + popup)")
    src = src.replace("LOGOK(\"rhmi_initialize SUCCESS - Light Control registered in ConnectedDrive\");",
                      "LOGOK(\"rhmi_initialize SUCCESS - Radar registered in ConnectedDrive\");")

    src = replace_once(
        src,
        """    /* ---- STAGE 8: initial checkbox + status ---- */
    LOGI("STAGE 8/8 - rhmi_setData (checkbox off, status Ready)");
    if (rhmi_set_bool(RADAR_MODEL_CHECKBOX, 0) != 0) goto fail;
    if (rhmi_set_string(RADAR_MODEL_STATUS, "Ready") != 0) goto fail;
    LOGOK("checkbox + status pushed");
""",
        """    LOGI("STAGE 8/9 - cds_create (speedActual, optional)");
    (void)cds_start();

    LOGI("STAGE 9/9 - overlay + checkbox from persist");
    radar_init();
    if (rhmi_set_bool(RADAR_MODEL_CHECKBOX, radar_popup_enabled()) != 0) goto fail;
    if (rhmi_set_string(RADAR_MODEL_STATUS, radar_status_line()) != 0) goto fail;
    LOGOK("checkbox + status pushed");
""",
    )

    src = replace_once(
        src,
        """    printf("==========================================================\\n");
    printf("  REGISTRATION COMPLETE\\n");
    printf("  ConnectedDrive -> Light Control\\n");
    printf("  Check 'Killswitch Engage' to turn exterior lights off (FEM+REM).\\n");
    printf("  Uncheck to restore. Leave this running.\\n");
    printf("==========================================================\\n\\n");
""",
        """    printf("==========================================================\\n");
    printf("  REGISTRATION COMPLETE\\n");
    printf("  ConnectedDrive -> Radar\\n");
    printf("  Check Popup to swap CID to the detector at 500 m.\\n");
    printf("  Uncheck: never touch WalControl / HmiMain3D visibility.\\n");
    printf("==========================================================\\n\\n");
""",
    )

    src = replace_once(
        src,
        """        sel.tv_sec = g_killswitch_on ? 1 : 2;
        sel.tv_usec = 0;
        nsel = select(g_sock + 1, &rfds, NULL, NULL, &sel);
        if (nsel < 0) {
            LOGE("select(): %s", strerror(errno));
            print_summary();
            break;
        }
        if (nsel == 0) {
            killswitch_keepalive();
            drain_pending_actions();
            continue;
        }
""",
        """        if (radar_popup_enabled()) {
            sel.tv_sec = 0;
            sel.tv_usec = 200000;
        } else {
            sel.tv_sec = 1;
            sel.tv_usec = 0;
        }
        nsel = select(g_sock + 1, &rfds, NULL, NULL, &sel);
        if (nsel < 0) {
            LOGE("select(): %s", strerror(errno));
            print_summary();
            break;
        }
        if (nsel == 0) {
            popup_keepalive();
            drain_pending_actions();
            continue;
        }
""",
    )

    src = replace_once(
        src,
        """        aid = event_action_id(rx, rx_len);
        if (aid == RADAR_ACTION_POPUP || aid == RADAR_ACTION_ENTRY) {
            handle_ra_action(aid);
        } else {
""",
        """        aid = event_action_id(rx, rx_len);
        if (aid == RADAR_ACTION_POPUP || aid == RADAR_ACTION_ENTRY) {
            handle_ra_action(aid);
        } else if (handle_cds_frame(rx, rx_len)) {
            popup_keepalive();
        } else {
""",
    )

    src = replace_once(
        src,
        """    if (g_killswitch_on)
        killswitch_set(0);
    zgw_close();
    bwriter_free(msg_id_val);
    bwriter_free(data_val);
    bwriter_free(h_val);
    bwriter_free(tr_val);
    return 0;

fail:
    LOGE("aborting.");
    if (g_killswitch_on)
        killswitch_set(0);
    zgw_close();
    print_summary();
    return 1;
}
""",
        """    radar_shutdown();
    bwriter_free(msg_id_val);
    bwriter_free(data_val);
    bwriter_free(h_val);
    bwriter_free(tr_val);
    return 0;

fail:
    LOGE("aborting.");
    radar_shutdown();
    print_summary();
    return 1;
}
""",
    )

    leftover = []
    for needle in ("g_killswitch", "zgw_", "ZGW_", "HSFZ_", "killswitch", "light_control"):
        if needle in src:
            leftover.append(needle)
    if leftover:
        raise SystemExit(f"leftover light-control symbols: {leftover}")

    out = HERE / "speeduntrap_rhmi.c"
    out.write_text(src, encoding="utf-8")
    print(f"wrote {out} ({len(src.splitlines())} lines)")


if __name__ == "__main__":
    main()
