/* usb_pad.c - USB game controllers and keyboards on the RP2040's USB port.
 *
 * TinyUSB runs as host (tusb_config.h). Three kinds of device are understood:
 *  - XInput pads (Xbox 360 protocol, and Xbox One "GIP"): what GameSir,
 *    8BitDo (X mode), PowerA, PDP and most PC pads speak when wired. TinyUSB
 *    has no class driver for them, so one lives here (vendor class 0xFF).
 *  - HID gamepads: the report descriptor is parsed for the X/Y axes, the hat
 *    switch and the buttons, so any standard pad works (DualShock 4/5,
 *    Switch-style HID pads, SNES USB clones, GameSir in Android/DInput mode).
 *  - HID keyboards (boot protocol): the same keys as the simulator.
 *
 * Each pad gets the next free player slot; pads_get() ORs it with the
 * SNES/NES port of the same player. Buttons are mapped by *position*: the
 * bottom face button is SNES B, the right one SNES A, left Y, top X.
 */
#include "usb_pad.h"

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/watchdog.h"
#include "tusb.h"
#include "host/usbh_pvt.h"

#include "cart_v1.h"

#define MAX_PLAYERS 2

static volatile uint16_t player_bits[MAX_PLAYERS];   /* pads */
static volatile uint16_t kb_bits[MAX_PLAYERS];       /* keyboard keys */
static uint8_t player_used[MAX_PLAYERS];   /* dev_addr owning the slot, 0 = free */

static int claim_player(uint8_t daddr) {
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (player_used[i] == daddr) return i;
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (!player_used[i]) { player_used[i] = daddr; return i; }
    return -1;
}

static void release_player(int p) {
    if (p < 0) return;
    player_used[p] = 0;
    player_bits[p] = 0;
}

/* TinyUSB's bare-metal delays need a millisecond clock. */
uint32_t tusb_time_millis_api(void) { return to_ms_since_boot(get_absolute_time()); }

/* ...and busy-wait while a device enumerates (debounce, reset): keep the
 * watchdog fed through those, they can add up to a second or two. */
void tusb_time_delay_ms_api(uint32_t ms) {
    uint32_t t0 = tusb_time_millis_api();
    while (tusb_time_millis_api() - t0 < ms) watchdog_update();
}

/* ======================================================= XInput driver ==== */

enum { XT_NONE, XT_360, XT_ONE };

typedef struct {
    uint8_t daddr, itf, type, ep_in, ep_out, in_size;
    int8_t  player;
    uint8_t seq;
} xinput_t;

static xinput_t __scratch_x("maddeck_usb") xin[MAX_PLAYERS];
CFG_TUH_MEM_SECTION static struct {
    TUH_EPBUF_DEF(in, 64);
    TUH_EPBUF_DEF(out, 8);      /* LED / power-on commands only */
} xin_buf[MAX_PLAYERS];

static xinput_t *xin_find(uint8_t daddr, uint8_t ep) {
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (xin[i].type && xin[i].daddr == daddr && (ep == 0xFF || xin[i].ep_in == ep || xin[i].ep_out == ep))
            return &xin[i];
    return NULL;
}

static bool xin_receive(xinput_t *x) {
    int i = (int)(x - xin);
    if (!usbh_edpt_claim(x->daddr, x->ep_in)) return false;
    if (!usbh_edpt_xfer(x->daddr, x->ep_in, xin_buf[i].in, x->in_size)) {
        usbh_edpt_release(x->daddr, x->ep_in);
        return false;
    }
    return true;
}

static bool xin_send(xinput_t *x, const uint8_t *data, uint8_t len) {
    int i = (int)(x - xin);
    if (!x->ep_out || !usbh_edpt_claim(x->daddr, x->ep_out)) return false;
    memcpy(xin_buf[i].out, data, len);
    if (!usbh_edpt_xfer(x->daddr, x->ep_out, xin_buf[i].out, len)) {
        usbh_edpt_release(x->daddr, x->ep_out);
        return false;
    }
    return true;
}

static bool xin_init(void) { memset(xin, 0, sizeof xin); return true; }
static bool xin_deinit(void) { return true; }

static bool xin_open(uint8_t rhport, uint8_t daddr, tusb_desc_interface_t const *d, uint16_t max_len) {
    (void)rhport;
    if (d->bInterfaceClass != TUSB_CLASS_VENDOR_SPECIFIC || d->bNumEndpoints < 1) return false;
    uint8_t type = XT_NONE;
    if (d->bInterfaceSubClass == 0x5D && d->bInterfaceProtocol == 0x01) type = XT_360;
    else if (d->bInterfaceSubClass == 0x47 && d->bInterfaceProtocol == 0xD0 &&
             d->bInterfaceNumber == 0 && d->bAlternateSetting == 0) type = XT_ONE;
    if (type == XT_NONE || xin_find(daddr, 0xFF)) return false;   /* one pad per device */

    xinput_t *x = NULL;
    for (int i = 0; i < MAX_PLAYERS; i++) if (!xin[i].type) { x = &xin[i]; break; }
    if (!x) return false;
    memset(x, 0, sizeof *x);

    /* walk this interface's descriptors for its interrupt endpoints */
    uint8_t const *p = (uint8_t const *)d, *end = p + max_len;
    for (p = tu_desc_next(p); p < end; p = tu_desc_next(p)) {
        if (tu_desc_type(p) == TUSB_DESC_INTERFACE) break;
        if (tu_desc_type(p) != TUSB_DESC_ENDPOINT) continue;
        tusb_desc_endpoint_t const *ep = (tusb_desc_endpoint_t const *)p;
        if (ep->bmAttributes.xfer != TUSB_XFER_INTERRUPT) continue;
        if (!tuh_edpt_open(daddr, ep)) return false;
        if (tu_edpt_dir(ep->bEndpointAddress) == TUSB_DIR_IN) {
            if (!x->ep_in) {
                x->ep_in = ep->bEndpointAddress;
                uint16_t sz = tu_edpt_packet_size(ep);
                x->in_size = (uint8_t)(sz > 64 ? 64 : sz);
            }
        } else if (!x->ep_out) {
            x->ep_out = ep->bEndpointAddress;
        }
    }
    if (!x->ep_in) return false;
    x->daddr = daddr;
    x->itf = d->bInterfaceNumber;
    x->type = type;
    x->player = -1;
    return true;
}

static bool xin_set_config(uint8_t daddr, uint8_t itf) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        xinput_t *x = &xin[i];
        if (!x->type || x->daddr != daddr || x->itf != itf) continue;
        x->player = (int8_t)claim_player(daddr);
        if (x->type == XT_ONE) {
            static const uint8_t power_on[] = {0x05, 0x20, 0x00, 0x01, 0x00};
            xin_send(x, power_on, sizeof power_on);   /* GIP pads stay silent without it */
        } else {
            uint8_t led[] = {0x01, 0x03, (uint8_t)(0x06 + (x->player > 0 ? 1 : 0))}; /* light "1"/"2" */
            xin_send(x, led, sizeof led);
        }
        printf("usb: XInput pad %s -> player %d\n", x->type == XT_ONE ? "(Xbox One)" : "(360)", x->player + 1);
        xin_receive(x);
    }
    usbh_driver_set_config_complete(daddr, itf);
    return true;
}

static int16_t rd16(const uint8_t *b) { return (int16_t)(b[0] | (b[1] << 8)); }

static uint16_t stick_bits(int16_t sx, int16_t sy, bool y_up_positive) {
    enum { DEAD = 16384 };      /* half deflection */
    uint16_t b = 0;
    if (sx < -DEAD) b |= PAD_LEFT;
    if (sx > DEAD) b |= PAD_RIGHT;
    if (y_up_positive ? sy > DEAD : sy < -DEAD) b |= PAD_UP;
    if (y_up_positive ? sy < -DEAD : sy > DEAD) b |= PAD_DOWN;
    return b;
}

static uint16_t xin_decode_360(const uint8_t *r, uint32_t n) {
    if (n < 14 || r[0] != 0x00) return 0xFFFF;   /* not an input report */
    uint16_t w = (uint16_t)(r[2] | (r[3] << 8)), b = 0;
    if (w & 0x0001) b |= PAD_UP;
    if (w & 0x0002) b |= PAD_DOWN;
    if (w & 0x0004) b |= PAD_LEFT;
    if (w & 0x0008) b |= PAD_RIGHT;
    if (w & 0x0010) b |= PAD_START;
    if (w & 0x0020) b |= PAD_SELECT;
    if (w & 0x0100) b |= PAD_L;
    if (w & 0x0200) b |= PAD_R;
    if (w & 0x0400) b |= PAD_SELECT | PAD_START;   /* Guide: hold for the menu */
    if (w & 0x1000) b |= PAD_B;   /* Xbox A (bottom) */
    if (w & 0x2000) b |= PAD_A;   /* Xbox B (right)  */
    if (w & 0x4000) b |= PAD_Y;   /* Xbox X (left)   */
    if (w & 0x8000) b |= PAD_X;   /* Xbox Y (top)    */
    if (r[4] > 128) b |= PAD_L;   /* triggers */
    if (r[5] > 128) b |= PAD_R;
    return b | stick_bits(rd16(r + 6), rd16(r + 8), true);
}

static uint16_t xin_decode_one(const uint8_t *r, uint32_t n) {
    if (n < 18 || r[0] != 0x20) return 0xFFFF;
    uint16_t b = 0;
    if (r[4] & 0x04) b |= PAD_START;
    if (r[4] & 0x08) b |= PAD_SELECT;
    if (r[4] & 0x10) b |= PAD_B;
    if (r[4] & 0x20) b |= PAD_A;
    if (r[4] & 0x40) b |= PAD_Y;
    if (r[4] & 0x80) b |= PAD_X;
    if (r[5] & 0x01) b |= PAD_UP;
    if (r[5] & 0x02) b |= PAD_DOWN;
    if (r[5] & 0x04) b |= PAD_LEFT;
    if (r[5] & 0x08) b |= PAD_RIGHT;
    if (r[5] & 0x10) b |= PAD_L;
    if (r[5] & 0x20) b |= PAD_R;
    if (rd16(r + 6) > 512) b |= PAD_L;   /* 10-bit triggers */
    if (rd16(r + 8) > 512) b |= PAD_R;
    return b | stick_bits(rd16(r + 10), rd16(r + 12), true);
}

static bool xin_xfer_cb(uint8_t daddr, uint8_t ep, xfer_result_t result, uint32_t n) {
    xinput_t *x = xin_find(daddr, ep);
    if (!x) return false;
    if (ep != x->ep_in) return true;       /* OUT (LED / power-on) finished */
    if (result == XFER_RESULT_SUCCESS && x->player >= 0) {
        const uint8_t *r = xin_buf[x - xin].in;
        uint16_t b = x->type == XT_ONE ? xin_decode_one(r, n) : xin_decode_360(r, n);
        if (b != 0xFFFF) player_bits[x->player] = b;
    }
    xin_receive(x);
    return true;
}

static void xin_close(uint8_t daddr) {
    for (int i = 0; i < MAX_PLAYERS; i++) {
        if (!xin[i].type || xin[i].daddr != daddr) continue;
        printf("usb: XInput pad removed (player %d)\n", xin[i].player + 1);
        release_player(xin[i].player);
        memset(&xin[i], 0, sizeof xin[i]);
    }
}

static const usbh_class_driver_t xinput_driver = {
    .name = "XINPUT",
    .init = xin_init,
    .deinit = xin_deinit,
    .open = xin_open,
    .set_config = xin_set_config,
    .xfer_cb = xin_xfer_cb,
    .close = xin_close,
};

usbh_class_driver_t const *usbh_app_driver_get_cb(uint8_t *count) {
    *count = 1;
    return &xinput_driver;
}

/* ===================================================== HID gamepads ======= */

typedef struct {        /* one value inside an input report */
    uint8_t  rid;       /* report ID (0 = report has no ID byte) */
    uint16_t off;       /* bit offset after the ID byte */
    uint8_t  size;      /* bits */
    int32_t  lmin, lmax;
} hid_field_t;

typedef struct {
    uint8_t     daddr, idx, kind;     /* kind: 0 unused, 1 gamepad, 2 keyboard */
    int8_t      player;
    bool        has_ids;
    hid_field_t x, y, hat, btn;       /* btn: first button; btn_count follow it */
    uint8_t     btn_count;
    uint8_t     map;                  /* MAP_*: HID button order */
} hid_pad_t;

static hid_pad_t __scratch_x("maddeck_usb") hidp[CFG_TUH_HID];   /* off main RAM */

/* Button orders. Indices are HID buttons 1..12; values are PAD_* bits. */
static const uint16_t map_xbox[12] =   /* most DInput pads: 1 bottom 2 right 3 left 4 top */
    {PAD_B, PAD_A, PAD_Y, PAD_X, PAD_L, PAD_R, PAD_L, PAD_R, PAD_SELECT, PAD_START, 0, 0};
static const uint16_t map_sony[12] =   /* DS4/DS5: square cross circle triangle */
    {PAD_Y, PAD_B, PAD_A, PAD_X, PAD_L, PAD_R, PAD_L, PAD_R, PAD_SELECT, PAD_START, 0, 0};
static const uint16_t map_snesclone[12] = /* DragonRise & co. SNES-shaped USB pads */
    {PAD_X, PAD_A, PAD_B, PAD_Y, PAD_L, PAD_R, PAD_L, PAD_R, PAD_SELECT, PAD_START, 0, 0};
static const uint16_t map_android[12] =  /* Android HID mode: A B C X Y Z L1 R1 L2 R2 Sel St */
    {PAD_B, PAD_A, 0, PAD_Y, PAD_X, 0, PAD_L, PAD_R, PAD_L, PAD_R, PAD_SELECT, PAD_START};
static const uint16_t *hid_maps[] = {map_xbox, map_sony, map_snesclone, map_android};
enum { MAP_XBOX, MAP_SONY, MAP_SNESCLONE, MAP_ANDROID };

/* Minimal HID report-descriptor walk: finds X, Y, hat switch and buttons. */
static bool hid_parse(hid_pad_t *h, const uint8_t *d, uint16_t len) {
    uint16_t usage_page = 0, usages[16];
    uint32_t umin = 0, umax = 0;
    int n_usages = 0, has_range = 0;
    int32_t lmin = 0, lmax = 0;
    uint32_t rsize = 0, rcount = 0;
    uint8_t rid = 0;
    uint16_t off[8] = {0};        /* bit offset per report ID (IDs folded mod 8) */
    bool found = false;
    int depth = 0, pad_depth = -1;  /* inside a Joystick/Gamepad application collection? */

    for (uint16_t i = 0; i < len;) {
        uint8_t pfx = d[i++];
        if (pfx == 0xFE) { if (i < len) i = (uint16_t)(i + 2 + d[i]); continue; }  /* long item */
        uint8_t sz = pfx & 3; if (sz == 3) sz = 4;
        uint8_t type = (pfx >> 2) & 3, tag = pfx >> 4;
        if (i + sz > len) break;
        uint32_t u = 0;
        for (int k = 0; k < sz; k++) u |= (uint32_t)d[i + k] << (8 * k);
        int32_t s = sz == 1 ? (int8_t)u : sz == 2 ? (int16_t)u : (int32_t)u;
        i = (uint16_t)(i + sz);

        if (type == 1) {                         /* global */
            switch (tag) {
            case 0: usage_page = (uint16_t)u; break;
            case 1: lmin = s; break;
            case 2: lmax = s; break;
            case 7: rsize = u; break;
            case 8: rid = (uint8_t)u; h->has_ids = true; break;
            case 9: rcount = u; break;
            }
        } else if (type == 2) {                  /* local */
            if (tag == 0 && n_usages < 16) usages[n_usages++] = (uint16_t)(sz == 4 ? u & 0xFFFF : u);
            else if (tag == 1) { umin = u; has_range = 1; }
            else if (tag == 2) { umax = u; has_range = 1; }
        } else if (type == 0) {                  /* main */
            if (tag == 8) {                      /* Input */
                uint16_t *o = &off[rid & 7];
                bool constant = u & 1, variable = u & 2;
                for (uint32_t k = 0; k < rcount; k++) {
                    hid_field_t f = {rid, *o, (uint8_t)rsize, lmin, lmax};
                    uint32_t usage = has_range ? umin + k
                                   : n_usages ? usages[k < (uint32_t)n_usages ? k : (uint32_t)n_usages - 1] : 0;
                    bool in_pad = pad_depth >= 0;
                    if (in_pad && !constant && variable && usage_page == 0x01) {
                        if (usage == 0x30 && !h->x.size) h->x = f, found = true;
                        if (usage == 0x31 && !h->y.size) h->y = f;
                        if (usage == 0x39 && !h->hat.size) h->hat = f, found = true;
                    }
                    if (in_pad && !constant && variable && usage_page == 0x09 && rsize == 1) {
                        if (!h->btn_count && usage == 1) h->btn = f;
                        if (h->btn.size && f.rid == h->btn.rid && usage >= 1 && usage <= 12 &&
                            f.off == h->btn.off + (usage - 1) && usage > h->btn_count)
                            h->btn_count = (uint8_t)usage, found = true;
                    }
                    *o = (uint16_t)(*o + rsize);
                }
            }
            if (tag == 10) {                     /* Collection */
                uint16_t cu = n_usages ? usages[0] : 0;
                if (u == 1 && depth == 0 && usage_page == 0x01 && (cu == 0x04 || cu == 0x05 || cu == 0x08))
                    pad_depth = depth;
                depth++;
            } else if (tag == 12 && depth > 0) {   /* End Collection */
                if (--depth == pad_depth) pad_depth = -1;
            }
            if (tag == 8 || tag == 9 || tag == 11 || tag == 10 || tag == 12) {
                n_usages = 0; has_range = 0; umin = umax = 0;
            }
        }
    }
    (void)umax;
    return found;
}

static int32_t hid_get(const hid_field_t *f, const uint8_t *r, uint16_t n) {
    uint32_t v = 0;
    for (int b = 0; b < f->size && b < 32; b++) {
        uint32_t bit = f->off + (uint32_t)b;
        if ((bit >> 3) >= n) return 0;
        if (r[bit >> 3] & (1u << (bit & 7))) v |= 1u << b;
    }
    if (f->lmin < 0 && f->size < 32 && (v & (1u << (f->size - 1))))
        return (int32_t)(v | ~((1u << f->size) - 1));    /* sign-extend */
    return (int32_t)v;
}

static uint16_t hid_axis(const hid_field_t *f, const uint8_t *r, uint16_t n, uint16_t neg, uint16_t pos) {
    if (!f->size) return 0;
    int32_t lo = f->lmin, hi = f->lmax;
    if (hi <= lo) { lo = 0; hi = f->size >= 31 ? 0x7FFFFFFF : (int32_t)((1u << f->size) - 1); }
    int32_t v = hid_get(f, r, n), mid = lo + (hi - lo) / 2, dead = (hi - lo) / 4;
    return v < mid - dead ? neg : v > mid + dead ? pos : 0;
}

static uint16_t hid_decode(const hid_pad_t *h, const uint8_t *r, uint16_t n) {
    uint8_t rid = 0;
    if (h->has_ids) { if (!n) return 0xFFFF; rid = r[0]; r++; n--; }
    uint16_t b = 0;
    bool any = false;
    if (h->btn_count && h->btn.rid == rid) {
        any = true;
        const uint16_t *map = hid_maps[h->map];
        for (int i = 0; i < h->btn_count; i++) {
            hid_field_t f = h->btn; f.off = (uint16_t)(h->btn.off + i);
            if (hid_get(&f, r, n)) b |= map[i];
        }
    }
    if (h->x.size && h->x.rid == rid) { any = true; b |= hid_axis(&h->x, r, n, PAD_LEFT, PAD_RIGHT); }
    if (h->y.size && h->y.rid == rid) { any = true; b |= hid_axis(&h->y, r, n, PAD_UP, PAD_DOWN); }
    if (h->hat.size && h->hat.rid == rid) {
        any = true;
        int32_t v = hid_get(&h->hat, r, n) - h->hat.lmin;
        if (h->hat.lmax - h->hat.lmin == 3) v *= 2;            /* 4-way hat */
        static const uint16_t dirs[8] = {
            PAD_UP, PAD_UP | PAD_RIGHT, PAD_RIGHT, PAD_DOWN | PAD_RIGHT,
            PAD_DOWN, PAD_DOWN | PAD_LEFT, PAD_LEFT, PAD_UP | PAD_LEFT};
        if (v >= 0 && v < 8) b |= dirs[v];
    }
    return any ? b : 0xFFFF;
}

/* Keyboard (boot protocol): same keys as the simulator. */
static const uint8_t kb_keys[2][12] = {
    /* B     Y     Sel   Start Up    Down  Left  Right A     X     L     R */
    {0x1D, 0x04, 0x00, 0x28, 0x52, 0x51, 0x50, 0x4F, 0x1B, 0x16, 0x14, 0x1A},  /* Z A - Ret arrows X S Q W */
    {0x0A, 0x17, 0x19, 0x05, 0x0C, 0x0E, 0x0D, 0x0F, 0x0B, 0x1C, 0x15, 0x18},  /* G T V B I K J L H Y R U */
};

static void kb_decode(const uint8_t *r, uint16_t n) {
    if (n < 8) return;
    uint16_t bits[2] = {0, 0};
    for (int k = 2; k < 8; k++) {
        if (!r[k]) continue;
        for (int p = 0; p < 2; p++)
            for (int i = 0; i < 12; i++)
                if (kb_keys[p][i] && r[k] == kb_keys[p][i]) bits[p] |= (uint16_t)(1u << i);
        if (r[k] == 0x2A) bits[0] |= PAD_SELECT;              /* Backspace */
    }
    if (r[0] & 0x20) bits[0] |= PAD_SELECT;                   /* Right Shift */
    /* A keyboard is a second set of keys for both players, not a pad of its own. */
    kb_bits[0] = bits[0];
    kb_bits[1] = bits[1];
}

static uint8_t pick_map(uint8_t daddr) {
    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(daddr, &vid, &pid);
    if (vid == 0x054C) return MAP_SONY;                        /* Sony */
    if (vid == 0x0079 || vid == 0x0810 || vid == 0x12BD) return MAP_SNESCLONE;
    if (vid == 0x2DC8) return MAP_ANDROID;                     /* 8BitDo D-mode */
    return MAP_XBOX;
}

void tuh_hid_mount_cb(uint8_t daddr, uint8_t idx, uint8_t const *desc, uint16_t len) {
    if (idx >= CFG_TUH_HID) return;
    hid_pad_t *h = &hidp[idx];
    memset(h, 0, sizeof *h);
    h->daddr = daddr;
    h->idx = idx;
    h->player = -1;
    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(daddr, &vid, &pid);
    uint8_t proto = tuh_hid_interface_protocol(daddr, idx);
    if (proto == HID_ITF_PROTOCOL_KEYBOARD) {
        h->kind = 2;
        printf("usb: keyboard %04x:%04x\n", vid, pid);
    } else if (proto == HID_ITF_PROTOCOL_NONE && hid_parse(h, desc, len)) {
        h->kind = 1;
        h->map = pick_map(daddr);
        h->player = (int8_t)claim_player(daddr);
        printf("usb: HID pad %04x:%04x, %u buttons%s%s -> player %d\n", vid, pid, h->btn_count,
               h->hat.size ? ", hat" : "", h->x.size ? ", stick" : "", h->player + 1);
    } else {
        printf("usb: HID device %04x:%04x ignored (not a pad or keyboard)\n", vid, pid);
        return;
    }
    tuh_hid_receive_report(daddr, idx);
}

void tuh_hid_umount_cb(uint8_t daddr, uint8_t idx) {
    if (idx >= CFG_TUH_HID) return;
    hid_pad_t *h = &hidp[idx];
    if (h->kind == 1) {
        printf("usb: HID pad removed (player %d)\n", h->player + 1);
        /* the slot may be shared by another interface of the same device */
        bool shared = false;
        for (int i = 0; i < CFG_TUH_HID; i++)
            if (i != idx && hidp[i].kind == 1 && hidp[i].player == h->player) shared = true;
        if (!shared) release_player(h->player);
    } else if (h->kind == 2) {
        kb_bits[0] = kb_bits[1] = 0;
    }
    (void)daddr;
    memset(h, 0, sizeof *h);
}

void tuh_hid_report_received_cb(uint8_t daddr, uint8_t idx, uint8_t const *r, uint16_t n) {
    if (idx < CFG_TUH_HID) {
        hid_pad_t *h = &hidp[idx];
        if (h->kind == 2) kb_decode(r, n);
        else if (h->kind == 1 && h->player >= 0) {
            uint16_t b = hid_decode(h, r, n);
            if (b != 0xFFFF) player_bits[h->player] = b;
        }
    }
    tuh_hid_receive_report(daddr, idx);
}

void tuh_mount_cb(uint8_t daddr) {
    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(daddr, &vid, &pid);
    printf("usb: device %04x:%04x connected (address %u)\n", vid, pid, daddr);
}

void tuh_umount_cb(uint8_t daddr) {
    printf("usb: device at address %u removed\n", daddr);
    for (int i = 0; i < MAX_PLAYERS; i++)
        if (player_used[i] == daddr) release_player(i);
}

/* ============================================================== API ======= */

void usb_pad_init(void) {
    tuh_init(BOARD_TUH_RHPORT);
}

void usb_pad_task(void) {
    tuh_task();
}

uint16_t usb_pad_get(int player) {
    return (player >= 0 && player < MAX_PLAYERS) ? (uint16_t)(player_bits[player] | kb_bits[player]) : 0;
}

int usb_pad_count(void) {
    int n = 0;
    for (int i = 0; i < MAX_PLAYERS; i++) n += player_used[i] != 0;
    return n;
}
