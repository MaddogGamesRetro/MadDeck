/* nes.c - MadDeck NES core (scanline PPU, integer APU). See nes.h.
 *
 * Timing model: the CPU runs instruction by instruction and counts cycles.
 * Each scanline is 341 PPU dots (= 113.67 CPU cycles). At dot 0 of a visible
 * line the whole line is drawn from the current PPU state; at dot 257 the
 * loopy Y increment and horizontal copy happen, exactly where the real PPU
 * does them. Sprite-0 hit is computed while drawing and becomes visible to
 * $2002 reads once the CPU reaches the dot where it happens.
 */
#include "nes.h"
#include <string.h>

#if defined(NES_IN_RAM)       /* firmware: run the hot paths from SRAM, not XIP flash */
#define HOT __attribute__((section(".time_critical.nes"), noinline))
#else
#define HOT
#endif

const uint32_t nes_palette_rgb[64] = {
    0x747474, 0x24188C, 0x0000A8, 0x44009C, 0x8C0074, 0xA80010, 0xA40000, 0x7C0800,
    0x402C00, 0x004400, 0x005000, 0x003C14, 0x183C5C, 0x000000, 0x000000, 0x000000,
    0xBCBCBC, 0x0070EC, 0x2038EC, 0x8000F0, 0xBC00BC, 0xE40058, 0xD82800, 0xC84C0C,
    0x887000, 0x009400, 0x00A800, 0x009038, 0x008088, 0x000000, 0x000000, 0x000000,
    0xFCFCFC, 0x3CBCFC, 0x5C94FC, 0xCC88FC, 0xF478FC, 0xFC74B4, 0xFC7460, 0xFC9838,
    0xF0BC3C, 0x80D010, 0x4CDC48, 0x58F898, 0x00E8D8, 0x787878, 0x000000, 0x000000,
    0xFCFCFC, 0xA8E4FC, 0xC4D4FC, 0xD4C8FC, 0xFCC4FC, 0xFCC4D8, 0xFCBCB0, 0xFCD8A8,
    0xFCE4A0, 0xE0FCA0, 0xA8F0BC, 0xB0FCCC, 0x9CFCF0, 0xC4C4C4, 0x000000, 0x000000,
};

/* Big buffers live on the heap only while a ROM is loaded, so the core
 * costs no static RAM when the console is running Wasm carts instead. */
#include <stdlib.h>
struct nes_mem {
    uint8_t ram[2048];
    uint8_t vram[4096];
    uint8_t chr_ram[8192];
    uint8_t sram[8192];
    int16_t audio_buf[NES_AUDIO_FRAMES_PER_FRAME * 2];
};
static struct nes_mem *M;
#define ram       (M->ram)
#define vram      (M->vram)
#define chr_ram   (M->chr_ram)
#define sram      (M->sram)
#define audio_buf (M->audio_buf)

/* ================================================================ cart === */
static const uint8_t *prg, *chr_rom;
static uint32_t prg_size, chr_size;
static int chr_is_ram, mapper, battery, mirror_hdr, four_screen;
static int sram_written;

static const uint8_t *prg_ptr[2];          /* $8000 / $C000 16 KB windows */
static uint32_t chr_off[2];                /* $0000 / $1000 4 KB windows */
static uint8_t mirroring;                  /* 0 one-screen lo, 1 hi, 2 vertical, 3 horizontal */

static uint8_t mmc_shift, mmc_ctrl, mmc_chr0, mmc_chr1, mmc_prg;
static uint8_t bank_reg;                   /* UxROM / CNROM */

static void banks_update(void) {
    uint32_t pbanks = prg_size / 0x4000;
    uint32_t cbytes = chr_is_ram ? sizeof chr_ram : chr_size;
    uint32_t cbanks = cbytes / 0x1000;
    uint32_t p0 = 0, p1 = pbanks - 1;
    switch (mapper) {
    case 1:
        switch ((mmc_ctrl >> 2) & 3) {
        case 0: case 1: p0 = (mmc_prg & 0x0E) % pbanks; p1 = p0 + 1; break;
        case 2: p0 = 0; p1 = (mmc_prg & 0x0F) % pbanks; break;
        default: p0 = (mmc_prg & 0x0F) % pbanks; p1 = pbanks - 1; break;
        }
        if (mmc_ctrl & 0x10) {
            chr_off[0] = (mmc_chr0 % cbanks) * 0x1000;
            chr_off[1] = (mmc_chr1 % cbanks) * 0x1000;
        } else {
            chr_off[0] = ((mmc_chr0 & 0x1E) % cbanks) * 0x1000;
            chr_off[1] = chr_off[0] + 0x1000;
        }
        mirroring = mmc_ctrl & 3;
        break;
    case 2:
        p0 = bank_reg % pbanks; p1 = pbanks - 1;
        chr_off[0] = 0; chr_off[1] = 0x1000;
        break;
    case 3:
        p0 = 0; p1 = pbanks - 1;
        chr_off[0] = ((bank_reg * 2u) % cbanks) * 0x1000;
        chr_off[1] = chr_off[0] + 0x1000;
        break;
    default:
        p0 = 0; p1 = pbanks - 1;
        chr_off[0] = 0; chr_off[1] = 0x1000;
        break;
    }
    if (mapper != 1) mirroring = mirror_hdr;
    prg_ptr[0] = prg + p0 * 0x4000;
    prg_ptr[1] = prg + p1 * 0x4000;
}

static void mapper_write(uint16_t a, uint8_t d) {
    if (mapper == 1) {
        if (d & 0x80) { mmc_shift = 0x10; mmc_ctrl |= 0x0C; banks_update(); return; }
        int done = mmc_shift & 1;
        mmc_shift = (uint8_t)((mmc_shift >> 1) | ((d & 1) << 4));
        if (!done) return;
        switch ((a >> 13) & 3) {
        case 0: mmc_ctrl = mmc_shift; break;
        case 1: mmc_chr0 = mmc_shift; break;
        case 2: mmc_chr1 = mmc_shift; break;
        case 3: mmc_prg = mmc_shift; break;
        }
        mmc_shift = 0x10;
        banks_update();
    } else if (mapper == 2 || mapper == 3) {
        bank_reg = d;
        banks_update();
    }
}

static inline uint8_t chr_read(uint16_t a) {
    uint32_t off = chr_off[(a >> 12) & 1] + (a & 0x0FFF);
    return chr_is_ram ? chr_ram[off & 0x1FFF] : chr_rom[off];
}

/* ================================================================= PPU === */
static uint8_t pal[32], oam[256];
static uint8_t ppuctrl, ppumask, ppustatus, oamaddr, ppu_latch, ppu_buf;
static uint16_t v, t;
static uint8_t fine_x, wtog;
static int nmi_pending;
static nes_line_cb_t line_cb;

static int32_t fdots;            /* PPU dots since the start of this frame */
static int32_t s0_hit_dot = -1;  /* frame dot at which sprite-0 hit happens */
static int32_t cyc;              /* CPU cycles since the current slice began (at dot fdots) */
#define NOW_DOTS() (fdots + cyc * 3)

static inline uint16_t nt_index(uint16_t a) {
    a &= 0x0FFF;
    if (four_screen) return a;
    switch (mirroring) {
    case 0: return a & 0x3FF;
    case 1: return 0x400 | (a & 0x3FF);
    case 2: return a & 0x7FF;
    default: return ((a >> 1) & 0x400) | (a & 0x3FF);
    }
}

static inline uint8_t pal_index(uint16_t a) {
    a &= 0x1F;
    if ((a & 0x13) == 0x10) a &= 0x0F;
    return (uint8_t)a;
}

static uint8_t ppu_mem_read(uint16_t a) {
    a &= 0x3FFF;
    if (a < 0x2000) return chr_read(a);
    if (a < 0x3F00) return vram[nt_index(a)];
    return pal[pal_index(a)];
}

static void ppu_mem_write(uint16_t a, uint8_t d) {
    a &= 0x3FFF;
    if (a < 0x2000) {
        if (chr_is_ram) chr_ram[(chr_off[(a >> 12) & 1] + (a & 0x0FFF)) & 0x1FFF] = d;
    } else if (a < 0x3F00) {
        vram[nt_index(a)] = d;
    } else {
        pal[pal_index(a)] = d & 0x3F;
    }
}

static inline int rendering(void) { return ppumask & 0x18; }

static void inc_y(void) {
    if ((v & 0x7000) != 0x7000) { v += 0x1000; return; }
    v &= (uint16_t)~0x7000;
    int y = (v & 0x03E0) >> 5;
    if (y == 29) { y = 0; v ^= 0x0800; }
    else if (y == 31) y = 0;
    else y++;
    v = (uint16_t)((v & ~0x03E0) | (y << 5));
}

static uint8_t flip8(uint8_t b) {
    b = (uint8_t)((b & 0xF0) >> 4 | (b & 0x0F) << 4);
    b = (uint8_t)((b & 0xCC) >> 2 | (b & 0x33) << 2);
    b = (uint8_t)((b & 0xAA) >> 1 | (b & 0x55) << 1);
    return b;
}

/* Draw scanline y (0-239) from the current state. Also detects sprite 0. */
static void HOT render_line(int y, int output) {
    static uint8_t bgbuf[NES_W + 16];   /* palette slot 0-15, 0 = transparent */
    static uint8_t spbuf[NES_W];        /* bit7 behind, bits 0-4 slot 16-31, 0 = none */
    static uint8_t out[NES_W];

    /* --- sprites for this line (OAM Y is one less than the first line) --- */
    int h = (ppuctrl & 0x20) ? 16 : 8, n = 0, s0_on_line = 0;
    int sp_on = (ppumask & 0x10) != 0;
    if (sp_on) {
        for (int i = 0; i < 64; i++) {
            int row = y - 1 - oam[i * 4];
            if (row < 0 || row >= h) continue;
            if (n == 8) { ppustatus |= 0x20; break; }
            if (i == 0) s0_on_line = 1;
            n++;
        }
    }
    if (!output && !s0_on_line) return;   /* frame skip: nothing to compute */

    /* --- background --- */
    const int bg_on = (ppumask & 0x08) != 0;
    if (bg_on) {
        uint16_t vv = v;
        const uint16_t base = (uint16_t)((ppuctrl & 0x10) << 8) + ((vv >> 12) & 7);
        uint8_t *dst = bgbuf;
        for (int tile = 0; tile < 33; tile++) {
            uint8_t ntb = vram[nt_index((uint16_t)(0x2000 | (vv & 0x0FFF)))];
            uint8_t at = vram[nt_index((uint16_t)(0x23C0 | (vv & 0x0C00) | ((vv >> 4) & 0x38) | ((vv >> 2) & 0x07)))];
            if (vv & 0x40) at >>= 4;
            if (vv & 0x02) at >>= 2;
            uint8_t palhi = (uint8_t)((at & 3) << 2);
            uint16_t pa = (uint16_t)(base + (ntb << 4));
            uint8_t lo = chr_read(pa), hi = chr_read((uint16_t)(pa + 8));
            for (int b = 7; b >= 0; b--) {
                uint8_t px = (uint8_t)(((lo >> b) & 1) | (((hi >> b) & 1) << 1));
                *dst++ = px ? (uint8_t)(palhi | px) : 0;
            }
            if ((vv & 0x001F) == 31) { vv &= (uint16_t)~0x001F; vv ^= 0x0400; }
            else vv++;
        }
    } else {
        memset(bgbuf, 0, sizeof bgbuf);
    }
    const uint8_t *bg = bgbuf + fine_x;
    int bg_clip = !(ppumask & 0x02), sp_clip = !(ppumask & 0x04);

    /* --- sprites --- */
    memset(spbuf, 0, sizeof spbuf);
    if (sp_on && n) {
        int drawn = 0;
        for (int i = 0; i < 64 && drawn < 8; i++) {
            int row = y - 1 - oam[i * 4];
            if (row < 0 || row >= h) continue;
            drawn++;
            uint8_t tile = oam[i * 4 + 1], attr = oam[i * 4 + 2], sx = oam[i * 4 + 3];
            if (attr & 0x80) row = h - 1 - row;
            uint16_t addr;
            if (h == 16) {
                addr = (uint16_t)(((tile & 1) << 12) | ((tile & 0xFE) << 4));
                if (row >= 8) { addr += 16; row -= 8; }
            } else {
                addr = (uint16_t)(((ppuctrl & 0x08) << 9) | (tile << 4));
            }
            addr = (uint16_t)(addr + row);
            uint8_t lo = chr_read(addr), hi = chr_read((uint16_t)(addr + 8));
            if (attr & 0x40) { lo = flip8(lo); hi = flip8(hi); }
            uint8_t slot = (uint8_t)(0x10 | ((attr & 3) << 2)), behind = (uint8_t)(attr & 0x20 ? 0x80 : 0);
            for (int dx = 0; dx < 8; dx++) {
                int x = sx + dx;
                if (x > 255) break;
                uint8_t px = (uint8_t)(((lo >> (7 - dx)) & 1) | (((hi >> (7 - dx)) & 1) << 1));
                if (!px) continue;
                if (i == 0 && bg_on && x != 255 && bg[x] && s0_hit_dot < 0 &&
                    !(x < 8 && (bg_clip || sp_clip)))
                    s0_hit_dot = y * 341 + x + 2;
                if (!spbuf[x]) spbuf[x] = (uint8_t)(behind | slot | px);
            }
        }
    }
    if (!output) return;

    /* --- compose --- */
    const uint8_t grey = (ppumask & 0x01) ? 0x30 : 0x3F;
    for (int x = 0; x < NES_W; x++) {
        uint8_t b = (bg_clip && x < 8) ? 0 : bg[x];
        uint8_t s = (sp_clip && x < 8) ? 0 : spbuf[x];
        uint8_t slot;
        if (s && (!b || !(s & 0x80))) slot = s & 0x1F;
        else slot = b;
        out[x] = pal[pal_index(slot)] & grey;
    }
    if (line_cb) line_cb(y, out);
}

static uint8_t ppu_reg_read(uint16_t a) {
    switch (a & 7) {
    case 2: {
        if (s0_hit_dot >= 0 && NOW_DOTS() >= s0_hit_dot) ppustatus |= 0x40;
        uint8_t r = (uint8_t)((ppustatus & 0xE0) | (ppu_latch & 0x1F));
        ppustatus &= 0x7F;
        wtog = 0;
        return ppu_latch = r;
    }
    case 4:
        return ppu_latch = oam[oamaddr];
    case 7: {
        uint8_t r;
        if ((v & 0x3FFF) >= 0x3F00) { r = ppu_mem_read(v); ppu_buf = ppu_mem_read((uint16_t)(v - 0x1000)); }
        else { r = ppu_buf; ppu_buf = ppu_mem_read(v); }
        v = (uint16_t)(v + ((ppuctrl & 0x04) ? 32 : 1));
        return ppu_latch = r;
    }
    }
    return ppu_latch;
}

static void ppu_reg_write(uint16_t a, uint8_t d) {
    ppu_latch = d;
    switch (a & 7) {
    case 0:
        if (!(ppuctrl & 0x80) && (d & 0x80) && (ppustatus & 0x80)) nmi_pending = 1;
        ppuctrl = d;
        t = (uint16_t)((t & 0xF3FF) | ((d & 3) << 10));
        break;
    case 1: ppumask = d; break;
    case 3: oamaddr = d; break;
    case 4: oam[oamaddr++] = d; break;
    case 5:
        if (!wtog) { t = (uint16_t)((t & ~0x001F) | (d >> 3)); fine_x = d & 7; }
        else t = (uint16_t)((t & 0x8C1F) | ((d & 0xF8) << 2) | ((d & 7) << 12));
        wtog ^= 1;
        break;
    case 6:
        if (!wtog) t = (uint16_t)((t & 0x00FF) | ((d & 0x3F) << 8));
        else { t = (uint16_t)((t & 0xFF00) | d); v = t; }
        wtog ^= 1;
        break;
    case 7:
        ppu_mem_write(v, d);
        v = (uint16_t)(v + ((ppuctrl & 0x04) ? 32 : 1));
        break;
    }
}

/* ================================================================= APU === */
/* Integer APU, advanced in batches between output samples. */
static const uint8_t LEN_TAB[32] = {
    10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
    12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30,
};
static const uint8_t DUTY[4] = {0x02, 0x06, 0x1E, 0xF9}; /* bit seq: 01000000 01100000 01111000 10011111 */
static const uint8_t TRI_SEQ[32] = {
    15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0,
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
};
static const uint16_t NOISE_TAB[16] = { /* CPU cycles */
    4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068,
};

typedef struct {
    int enabled;
    uint8_t duty, halt, constvol, vol, env_start, env_div, env_decay;
    uint8_t sw_en, sw_period, sw_neg, sw_shift, sw_reload, sw_div, seq, len, ones;
    uint16_t period;
    int32_t acc;                 /* CPU cycles into the current step */
} pulse_t;

static pulse_t sq[2];
static struct { int enabled; uint8_t halt, lin_load, lin, lin_reload, len, seq; uint16_t period; int32_t acc; } tri;
static struct { int enabled; uint8_t halt, constvol, vol, env_start, env_div, env_decay, mode, len; uint16_t period, lfsr; int32_t acc; } noi;
static uint8_t dmc_level;
static int frame_mode5;
static int32_t frame_cyc;        /* CPU cycles into the frame sequence */

static uint16_t pulse_mix[31], tnd_mix[203];
static int audio_n;
static int32_t hp_prev_in, hp_prev_out;

/* step = CPU cycles per output sample, 16.16 fixed point, chosen so a frame
 * (89342 dots / 3) yields exactly NES_AUDIO_FRAMES_PER_FRAME samples. */
#define FRAME_DOTS 89342
static const uint32_t SAMPLE_STEP = (uint32_t)(((uint64_t)FRAME_DOTS << 16) / (3u * NES_AUDIO_FRAMES_PER_FRAME));
static uint32_t sample_acc;      /* 16.16 CPU cycles not yet turned into samples */
static uint32_t sample_phase;    /* 16.16 running cycle position, for whole-cycle steps */

static void mix_tables_init(void) {
    /* pulse: 95.52 / (8128/n + 100); tnd: 163.67 / (24329/n + 100); scaled to 0..~60000 */
    for (int n = 0; n < 31; n++)
        pulse_mix[n] = n ? (uint16_t)(95.52 * 65535.0 / (8128.0 / n + 100.0) / 1.0) : 0;
    for (int n = 0; n < 203; n++)
        tnd_mix[n] = n ? (uint16_t)(163.67 * 65535.0 / (24329.0 / n + 100.0) / 1.0) : 0;
}

static void env_clock(uint8_t *start, uint8_t *div, uint8_t *decay, uint8_t vol, uint8_t loop) {
    if (*start) { *start = 0; *decay = 15; *div = vol; }
    else if (*div == 0) { *div = vol; if (*decay) (*decay)--; else if (loop) *decay = 15; }
    else (*div)--;
}

static uint16_t sweep_target(const pulse_t *p) {
    uint16_t ch = p->period >> p->sw_shift;
    return p->sw_neg ? (uint16_t)(p->period - ch - p->ones) : (uint16_t)(p->period + ch);
}
static int sweep_mutes(const pulse_t *p) { return !p->sw_neg && sweep_target(p) > 0x7FF; }

static void quarter_frame(void) {
    for (int i = 0; i < 2; i++) env_clock(&sq[i].env_start, &sq[i].env_div, &sq[i].env_decay, sq[i].vol, sq[i].halt);
    env_clock(&noi.env_start, &noi.env_div, &noi.env_decay, noi.vol, noi.halt);
    if (tri.lin_reload) tri.lin = tri.lin_load;
    else if (tri.lin) tri.lin--;
    if (!tri.halt) tri.lin_reload = 0;
}

static void half_frame(void) {
    for (int i = 0; i < 2; i++) {
        pulse_t *p = &sq[i];
        if (!p->halt && p->len) p->len--;
        if (p->sw_div == 0 && p->sw_en && p->sw_shift && p->period >= 8 && !sweep_mutes(p))
            p->period = sweep_target(p);
        if (p->sw_div == 0 || p->sw_reload) { p->sw_div = p->sw_period; p->sw_reload = 0; }
        else p->sw_div--;
    }
    if (!tri.halt && tri.len) tri.len--;
    if (!noi.halt && noi.len) noi.len--;
}

/* Advance the frame sequencer by `cyc` CPU cycles. */
static void sequencer_run(int32_t cyc) {
    while (cyc > 0) {
        static const int32_t steps4[4] = {7457, 14913, 22371, 29829};
        static const int32_t steps5[5] = {7457, 14913, 22371, 29829, 37281};
        const int32_t *st = frame_mode5 ? steps5 : steps4;
        int ns = frame_mode5 ? 5 : 4;
        int32_t next = 0;
        int idx = 0;
        for (idx = 0; idx < ns; idx++) if (st[idx] > frame_cyc) { next = st[idx]; break; }
        int32_t d = next - frame_cyc;
        if (d > cyc) { frame_cyc += cyc; return; }
        cyc -= d;
        frame_cyc = next;
        if (frame_mode5) {
            if (idx != 3) quarter_frame();
            if (idx == 1 || idx == 4) half_frame();
        } else {
            quarter_frame();
            if (idx == 1 || idx == 3) half_frame();
        }
        if (idx == ns - 1) frame_cyc = 0;
    }
}

static inline int pulse_out(pulse_t *p, int32_t cyc) {
    if (p->period >= 8) {
        int32_t per = 2 * (p->period + 1);
        p->acc += cyc;
        if (p->acc >= per) {
            int32_t steps = p->acc / per;
            p->acc -= steps * per;
            p->seq = (uint8_t)((p->seq + steps) & 7);
        }
    }
    if (!p->len || p->period < 8 || sweep_mutes(p) || !((DUTY[p->duty] >> p->seq) & 1)) return 0;
    return p->constvol ? p->vol : p->env_decay;
}

static void HOT apu_sample(int32_t cyc) {
    sequencer_run(cyc);
    int p1 = pulse_out(&sq[0], cyc), p2 = pulse_out(&sq[1], cyc);

    if (tri.len && tri.lin && tri.period > 1) {
        int32_t per = tri.period + 1;
        tri.acc += cyc;
        if (tri.acc >= per) {
            int32_t steps = tri.acc / per;
            tri.acc -= steps * per;
            tri.seq = (uint8_t)((tri.seq + steps) & 31);
        }
    }
    int tr = TRI_SEQ[tri.seq];

    noi.acc += cyc;
    while (noi.acc >= noi.period) {
        noi.acc -= noi.period;
        uint16_t fb = (uint16_t)((noi.lfsr & 1) ^ ((noi.lfsr >> (noi.mode ? 6 : 1)) & 1));
        noi.lfsr = (uint16_t)((noi.lfsr >> 1) | (fb << 14));
    }
    int nz = (noi.len && !(noi.lfsr & 1)) ? (noi.constvol ? noi.vol : noi.env_decay) : 0;

    int32_t s = pulse_mix[p1 + p2] + tnd_mix[3 * tr + 2 * nz + dmc_level];   /* 0..~65535 */
    /* DC-blocking high-pass: y = x - x' + 0.996 y' */
    int32_t hp = s - hp_prev_in + ((hp_prev_out * 255) >> 8);
    hp_prev_in = s;
    hp_prev_out = hp;
    int32_t o = hp + hp / 4;
    if (o > 32767) o = 32767;
    if (o < -32768) o = -32768;
    if (audio_n < NES_AUDIO_FRAMES_PER_FRAME) {
        audio_buf[audio_n * 2] = (int16_t)o;
        audio_buf[audio_n * 2 + 1] = (int16_t)o;
        audio_n++;
    }
}

/* Produce samples for `cyc` more CPU cycles. */
static void apu_run(int32_t cyc) {
    sample_acc += (uint32_t)cyc << 16;
    while (sample_acc >= SAMPLE_STEP) {
        sample_acc -= SAMPLE_STEP;
        uint32_t before = sample_phase >> 16;
        sample_phase += SAMPLE_STEP;
        apu_sample((int32_t)(((sample_phase >> 16) - before) & 0xFFFF));
    }
}

static void apu_write(uint16_t a, uint8_t d) {
    if (a <= 0x4007) {
        pulse_t *p = &sq[(a >> 2) & 1];
        switch (a & 3) {
        case 0: p->duty = d >> 6; p->halt = (d >> 5) & 1; p->constvol = (d >> 4) & 1; p->vol = d & 15; break;
        case 1: p->sw_en = d >> 7; p->sw_period = (d >> 4) & 7; p->sw_neg = (d >> 3) & 1; p->sw_shift = d & 7; p->sw_reload = 1; break;
        case 2: p->period = (uint16_t)((p->period & 0x700) | d); break;
        case 3:
            p->period = (uint16_t)((p->period & 0xFF) | ((d & 7) << 8));
            if (p->enabled) p->len = LEN_TAB[d >> 3];
            p->seq = 0; p->env_start = 1;
            break;
        }
        return;
    }
    switch (a) {
    case 0x4008: tri.halt = d >> 7; tri.lin_load = d & 0x7F; break;
    case 0x400A: tri.period = (uint16_t)((tri.period & 0x700) | d); break;
    case 0x400B:
        tri.period = (uint16_t)((tri.period & 0xFF) | ((d & 7) << 8));
        if (tri.enabled) tri.len = LEN_TAB[d >> 3];
        tri.lin_reload = 1;
        break;
    case 0x400C: noi.halt = (d >> 5) & 1; noi.constvol = (d >> 4) & 1; noi.vol = d & 15; break;
    case 0x400E: noi.mode = d >> 7; noi.period = NOISE_TAB[d & 15]; break;
    case 0x400F: if (noi.enabled) noi.len = LEN_TAB[d >> 3]; noi.env_start = 1; break;
    case 0x4011: dmc_level = d & 0x7F; break;
    case 0x4015:
        sq[0].enabled = d & 1; sq[1].enabled = (d >> 1) & 1;
        tri.enabled = (d >> 2) & 1; noi.enabled = (d >> 3) & 1;
        if (!sq[0].enabled) sq[0].len = 0;
        if (!sq[1].enabled) sq[1].len = 0;
        if (!tri.enabled) tri.len = 0;
        if (!noi.enabled) noi.len = 0;
        break;
    case 0x4017:
        frame_mode5 = d >> 7;
        frame_cyc = 0;
        if (frame_mode5) { quarter_frame(); half_frame(); }
        break;
    }
}

static uint8_t apu_status(void) {
    return (uint8_t)((sq[0].len ? 1 : 0) | (sq[1].len ? 2 : 0) | (tri.len ? 4 : 0) | (noi.len ? 8 : 0));
}

/* ================================================================= bus === */
static uint8_t pads[2], pad_shift[2], pad_strobe, open_bus;

static void oam_dma(uint8_t page);

static uint8_t HOT bus_read(uint16_t a) {
    cyc++;
    if (a >= 0x8000) return open_bus = prg_ptr[(a >> 14) & 1][a & 0x3FFF];
    if (a < 0x2000) return open_bus = ram[a & 0x7FF];
    uint8_t r = open_bus;
    if (a < 0x4000) {
        r = ppu_reg_read(a);
    } else if (a == 0x4015) {
        r = apu_status();
    } else if (a == 0x4016 || a == 0x4017) {
        int p = a & 1;
        if (pad_strobe) pad_shift[p] = pads[p];
        r = (uint8_t)((open_bus & 0xE0) | (pad_shift[p] & 1));
        if (!pad_strobe) pad_shift[p] = (uint8_t)((pad_shift[p] >> 1) | 0x80);
    } else if (a >= 0x6000) {
        r = sram[a & 0x1FFF];
    }
    return open_bus = r;
}

static void HOT bus_write(uint16_t a, uint8_t d) {
    cyc++;
    open_bus = d;
    if (a < 0x2000) { ram[a & 0x7FF] = d; return; }
    if (a < 0x4000) { ppu_reg_write(a, d); return; }
    if (a == 0x4014) { oam_dma(d); return; }
    if (a == 0x4016) {
        pad_strobe = d & 1;
        if (pad_strobe) { pad_shift[0] = pads[0]; pad_shift[1] = pads[1]; }
        return;
    }
    if (a < 0x4018) { apu_write(a, d); return; }
    if (a >= 0x6000 && a < 0x8000) {
        if (sram[a & 0x1FFF] != d) { sram[a & 0x1FFF] = d; sram_written = 1; }
        return;
    }
    if (a >= 0x8000) mapper_write(a, d);
}

static void oam_dma(uint8_t page) {
    cyc += 513;
    for (int i = 0; i < 256; i++) {
        uint16_t src = (uint16_t)(page << 8 | i);
        uint8_t b = src < 0x2000 ? ram[src & 0x7FF] : (src >= 0x8000 ? prg_ptr[(src >> 14) & 1][src & 0x3FFF]
                                                       : (src >= 0x6000 ? sram[src & 0x1FFF] : 0));
        oam[(uint8_t)(oamaddr + i)] = b;
    }
}

/* ================================================================= CPU === */
static uint8_t A, X, Y, S, P;
static uint16_t PC;
enum { FC = 1, FZ = 2, FI = 4, FD = 8, FB = 16, FU = 32, FV = 64, FN = 128 };

#define DUMMY() (cyc++)

static inline void setzn(uint8_t r) { P = (uint8_t)((P & ~(FZ | FN)) | (r ? 0 : FZ) | (r & FN)); }
static inline void push(uint8_t d) { ram[0x100 | S--] = d; cyc++; }
static inline uint8_t pull(void) { cyc++; return ram[0x100 | ++S]; }

static void interrupt(uint16_t vec, int brk) {
    if (!brk) { DUMMY(); DUMMY(); }
    push((uint8_t)(PC >> 8));
    push((uint8_t)(PC & 0xFF));
    push((uint8_t)(P | FU | (brk ? FB : 0)));
    P |= FI;
    uint8_t lo = bus_read(vec);
    PC = (uint16_t)(lo | (bus_read((uint16_t)(vec + 1)) << 8));
}

static inline uint16_t a_imm(void) { return PC++; }
static inline uint16_t a_zp(void) { return bus_read(PC++); }
static inline uint16_t a_zpx(void) { uint8_t b = bus_read(PC++); DUMMY(); return (uint8_t)(b + X); }
static inline uint16_t a_zpy(void) { uint8_t b = bus_read(PC++); DUMMY(); return (uint8_t)(b + Y); }
static inline uint16_t a_abs(void) { uint8_t lo = bus_read(PC++); return (uint16_t)(lo | (bus_read(PC++) << 8)); }
static inline uint16_t a_abi(uint8_t i, int wr) {
    uint16_t base = a_abs(), ad = (uint16_t)(base + i);
    if (wr || ((base ^ ad) & 0xFF00)) DUMMY();
    return ad;
}
static inline uint16_t a_izx(void) {
    uint8_t b = (uint8_t)(bus_read(PC++) + X);
    DUMMY();
    uint8_t lo = ram[b];
    uint8_t hi = ram[(uint8_t)(b + 1)];
    cyc += 2;
    return (uint16_t)(lo | (hi << 8));
}
static inline uint16_t a_izy(int wr) {
    uint8_t b = bus_read(PC++);
    uint16_t base = (uint16_t)(ram[b] | (ram[(uint8_t)(b + 1)] << 8));
    cyc += 2;
    uint16_t ad = (uint16_t)(base + Y);
    if (wr || ((base ^ ad) & 0xFF00)) DUMMY();
    return ad;
}

static inline void op_adc(uint8_t m) {
    unsigned s = A + m + (P & FC);
    P = (uint8_t)((P & ~(FC | FV)) | (s > 0xFF ? FC : 0) | ((~(A ^ m) & (A ^ s) & 0x80) ? FV : 0));
    A = (uint8_t)s;
    setzn(A);
}
static inline void op_cmp(uint8_t r, uint8_t m) {
    P = (uint8_t)((P & ~FC) | (r >= m ? FC : 0));
    setzn((uint8_t)(r - m));
}
static inline uint8_t op_asl(uint8_t m) { P = (uint8_t)((P & ~FC) | (m >> 7)); m <<= 1; setzn(m); return m; }
static inline uint8_t op_lsr(uint8_t m) { P = (uint8_t)((P & ~FC) | (m & 1)); m >>= 1; setzn(m); return m; }
static inline uint8_t op_rol(uint8_t m) {
    uint8_t c = P & FC;
    P = (uint8_t)((P & ~FC) | (m >> 7));
    m = (uint8_t)((m << 1) | c);
    setzn(m);
    return m;
}
static inline uint8_t op_ror(uint8_t m) {
    uint8_t c = (uint8_t)((P & FC) << 7);
    P = (uint8_t)((P & ~FC) | (m & 1));
    m = (uint8_t)((m >> 1) | c);
    setzn(m);
    return m;
}

static inline void branch(int cond) {
    int8_t off = (int8_t)bus_read(PC++);
    if (!cond) return;
    DUMMY();
    uint16_t np = (uint16_t)(PC + off);
    if ((np ^ PC) & 0xFF00) DUMMY();
    PC = np;
}

#define RD(mode) bus_read(mode)
#define RMW(mode, fn) do { uint16_t ad_ = (mode); uint8_t m_ = bus_read(ad_); DUMMY(); bus_write(ad_, fn(m_)); } while (0)

static void cpu_step(void) {
    if (nmi_pending) { nmi_pending = 0; interrupt(0xFFFA, 0); return; }
    uint8_t op = bus_read(PC++);
    uint16_t ad;
    switch (op) {
    case 0xA9: A = RD(a_imm()); setzn(A); break;
    case 0xA5: A = RD(a_zp()); setzn(A); break;
    case 0xB5: A = RD(a_zpx()); setzn(A); break;
    case 0xAD: A = RD(a_abs()); setzn(A); break;
    case 0xBD: A = RD(a_abi(X, 0)); setzn(A); break;
    case 0xB9: A = RD(a_abi(Y, 0)); setzn(A); break;
    case 0xA1: A = RD(a_izx()); setzn(A); break;
    case 0xB1: A = RD(a_izy(0)); setzn(A); break;
    case 0xA2: X = RD(a_imm()); setzn(X); break;
    case 0xA6: X = RD(a_zp()); setzn(X); break;
    case 0xB6: X = RD(a_zpy()); setzn(X); break;
    case 0xAE: X = RD(a_abs()); setzn(X); break;
    case 0xBE: X = RD(a_abi(Y, 0)); setzn(X); break;
    case 0xA0: Y = RD(a_imm()); setzn(Y); break;
    case 0xA4: Y = RD(a_zp()); setzn(Y); break;
    case 0xB4: Y = RD(a_zpx()); setzn(Y); break;
    case 0xAC: Y = RD(a_abs()); setzn(Y); break;
    case 0xBC: Y = RD(a_abi(X, 0)); setzn(Y); break;
    case 0x85: bus_write(a_zp(), A); break;
    case 0x95: bus_write(a_zpx(), A); break;
    case 0x8D: bus_write(a_abs(), A); break;
    case 0x9D: bus_write(a_abi(X, 1), A); break;
    case 0x99: bus_write(a_abi(Y, 1), A); break;
    case 0x81: bus_write(a_izx(), A); break;
    case 0x91: bus_write(a_izy(1), A); break;
    case 0x86: bus_write(a_zp(), X); break;
    case 0x96: bus_write(a_zpy(), X); break;
    case 0x8E: bus_write(a_abs(), X); break;
    case 0x84: bus_write(a_zp(), Y); break;
    case 0x94: bus_write(a_zpx(), Y); break;
    case 0x8C: bus_write(a_abs(), Y); break;
    case 0xAA: DUMMY(); X = A; setzn(X); break;
    case 0xA8: DUMMY(); Y = A; setzn(Y); break;
    case 0x8A: DUMMY(); A = X; setzn(A); break;
    case 0x98: DUMMY(); A = Y; setzn(A); break;
    case 0xBA: DUMMY(); X = S; setzn(X); break;
    case 0x9A: DUMMY(); S = X; break;
    case 0x48: DUMMY(); push(A); break;
    case 0x08: DUMMY(); push((uint8_t)(P | FB | FU)); break;
    case 0x68: DUMMY(); DUMMY(); A = pull(); setzn(A); break;
    case 0x28: DUMMY(); DUMMY(); P = (uint8_t)((pull() & ~FB) | FU); break;
#define ALU(base, body) \
    case base + 0x09: { uint8_t m = RD(a_imm()); body; } break; \
    case base + 0x05: { uint8_t m = RD(a_zp()); body; } break; \
    case base + 0x15: { uint8_t m = RD(a_zpx()); body; } break; \
    case base + 0x0D: { uint8_t m = RD(a_abs()); body; } break; \
    case base + 0x1D: { uint8_t m = RD(a_abi(X, 0)); body; } break; \
    case base + 0x19: { uint8_t m = RD(a_abi(Y, 0)); body; } break; \
    case base + 0x01: { uint8_t m = RD(a_izx()); body; } break; \
    case base + 0x11: { uint8_t m = RD(a_izy(0)); body; } break;
    ALU(0x00, A |= m; setzn(A))
    ALU(0x20, A &= m; setzn(A))
    ALU(0x40, A ^= m; setzn(A))
    ALU(0x60, op_adc(m))
    ALU(0xE0, op_adc((uint8_t)~m))
    ALU(0xC0, op_cmp(A, m))
#undef ALU
    case 0xEB: op_adc((uint8_t)~RD(a_imm())); break;
    case 0xE0: op_cmp(X, RD(a_imm())); break;
    case 0xE4: op_cmp(X, RD(a_zp())); break;
    case 0xEC: op_cmp(X, RD(a_abs())); break;
    case 0xC0: op_cmp(Y, RD(a_imm())); break;
    case 0xC4: op_cmp(Y, RD(a_zp())); break;
    case 0xCC: op_cmp(Y, RD(a_abs())); break;
    case 0x24: case 0x2C: {
        uint8_t m = RD(op == 0x24 ? a_zp() : a_abs());
        P = (uint8_t)((P & ~(FZ | FV | FN)) | ((A & m) ? 0 : FZ) | (m & (FV | FN)));
        break;
    }
#define SHF(base, fn) \
    case base + 0x0A: DUMMY(); A = fn(A); break; \
    case base + 0x06: RMW(a_zp(), fn); break; \
    case base + 0x16: RMW(a_zpx(), fn); break; \
    case base + 0x0E: RMW(a_abs(), fn); break; \
    case base + 0x1E: RMW(a_abi(X, 1), fn); break;
    SHF(0x00, op_asl)
    SHF(0x20, op_rol)
    SHF(0x40, op_lsr)
    SHF(0x60, op_ror)
#undef SHF
    case 0xE6: ad = a_zp(); goto inc;
    case 0xF6: ad = a_zpx(); goto inc;
    case 0xEE: ad = a_abs(); goto inc;
    case 0xFE: ad = a_abi(X, 1);
    inc: { uint8_t m = bus_read(ad); DUMMY(); m++; setzn(m); bus_write(ad, m); } break;
    case 0xC6: ad = a_zp(); goto dec;
    case 0xD6: ad = a_zpx(); goto dec;
    case 0xCE: ad = a_abs(); goto dec;
    case 0xDE: ad = a_abi(X, 1);
    dec: { uint8_t m = bus_read(ad); DUMMY(); m--; setzn(m); bus_write(ad, m); } break;
    case 0xE8: DUMMY(); X++; setzn(X); break;
    case 0xC8: DUMMY(); Y++; setzn(Y); break;
    case 0xCA: DUMMY(); X--; setzn(X); break;
    case 0x88: DUMMY(); Y--; setzn(Y); break;
    case 0x18: DUMMY(); P &= ~FC; break;
    case 0x38: DUMMY(); P |= FC; break;
    case 0x58: DUMMY(); P &= ~FI; break;
    case 0x78: DUMMY(); P |= FI; break;
    case 0xB8: DUMMY(); P &= ~FV; break;
    case 0xD8: DUMMY(); P &= ~FD; break;
    case 0xF8: DUMMY(); P |= FD; break;
    case 0x10: branch(!(P & FN)); break;
    case 0x30: branch(P & FN); break;
    case 0x50: branch(!(P & FV)); break;
    case 0x70: branch(P & FV); break;
    case 0x90: branch(!(P & FC)); break;
    case 0xB0: branch(P & FC); break;
    case 0xD0: branch(!(P & FZ)); break;
    case 0xF0: branch(P & FZ); break;
    case 0x4C: PC = a_abs(); break;
    case 0x6C: {
        uint16_t p = a_abs();
        uint8_t lo = bus_read(p);
        PC = (uint16_t)(lo | (bus_read((uint16_t)((p & 0xFF00) | ((p + 1) & 0xFF))) << 8));
        break;
    }
    case 0x20: {
        uint8_t lo = bus_read(PC++);
        DUMMY();
        push((uint8_t)(PC >> 8));
        push((uint8_t)(PC & 0xFF));
        PC = (uint16_t)(lo | (bus_read(PC) << 8));
        break;
    }
    case 0x60: {
        DUMMY(); DUMMY();
        uint8_t lo = pull();
        PC = (uint16_t)(lo | (pull() << 8));
        DUMMY(); PC++;
        break;
    }
    case 0x40: {
        DUMMY(); DUMMY();
        P = (uint8_t)((pull() & ~FB) | FU);
        uint8_t lo = pull();
        PC = (uint16_t)(lo | (pull() << 8));
        break;
    }
    case 0x00: DUMMY(); PC++; interrupt(0xFFFE, 1); break;
    case 0xEA: case 0x1A: case 0x3A: case 0x5A: case 0x7A: case 0xDA: case 0xFA: DUMMY(); break;
    case 0x80: case 0x82: case 0x89: case 0xC2: case 0xE2: PC++; cyc++; break;
    case 0x04: case 0x44: case 0x64: (void)a_zp(); cyc++; break;
    case 0x14: case 0x34: case 0x54: case 0x74: case 0xD4: case 0xF4: (void)a_zpx(); cyc++; break;
    case 0x0C: (void)a_abs(); cyc++; break;
    case 0x1C: case 0x3C: case 0x5C: case 0x7C: case 0xDC: case 0xFC: (void)a_abi(X, 0); cyc++; break;
    default: DUMMY(); break;   /* other unofficial opcodes: 2-cycle NOP */
    }
}

/* ============================================================ the box === */
/* Run the CPU until the frame reaches dot `target`. */
static void run_to(int32_t target) {
    while (fdots + cyc * 3 < target) cpu_step();
    fdots += cyc * 3;
    apu_run(cyc);
    cyc = 0;
}

void nes_run_frame(int skip_render) {
    audio_n = 0;
    s0_hit_dot = -1;
    for (int line = 0; line < 262; line++) {
        int32_t ls = line * 341;
        if (line < 240) {
            if (rendering()) render_line(line, !skip_render);
            else if (!skip_render && line_cb) {
                static uint8_t blank[NES_W];
                uint8_t c = pal[0] & ((ppumask & 0x01) ? 0x30 : 0x3F);
                memset(blank, c, sizeof blank);
                line_cb(line, blank);
            }
        } else if (line == 241) {
            run_to(ls + 1);
            ppustatus |= 0x80;
            if (ppuctrl & 0x80) nmi_pending = 1;
        } else if (line == 261) {
            run_to(ls + 1);
            ppustatus &= 0x1F;          /* clear vblank, sprite 0, overflow */
            s0_hit_dot = -1;
        }
        run_to(ls + 257);
        if (rendering() && (line < 240 || line == 261)) {
            inc_y();
            v = (uint16_t)((v & ~0x041F) | (t & 0x041F));
            if (line == 261) v = (uint16_t)((v & ~0x7BE0) | (t & 0x7BE0));
        }
        run_to(ls + 341);
        if (s0_hit_dot >= 0 && fdots >= s0_hit_dot) ppustatus |= 0x40;
    }
    fdots -= FRAME_DOTS;
    /* pad the audio if rounding left the buffer one short */
    while (audio_n < NES_AUDIO_FRAMES_PER_FRAME) {
        audio_buf[audio_n * 2] = audio_n ? audio_buf[audio_n * 2 - 2] : 0;
        audio_buf[audio_n * 2 + 1] = audio_buf[audio_n * 2];
        audio_n++;
    }
}

const char *nes_load(const uint8_t *rom, size_t size) {
    if (size < 16 || memcmp(rom, "NES\x1A", 4) != 0) return "not an iNES ROM";
    uint32_t p = (uint32_t)rom[4] * 0x4000, c = (uint32_t)rom[5] * 0x2000;
    int m = (rom[6] >> 4) | (rom[7] & 0xF0);
    if ((rom[7] & 0x0C) == 0x08) m = (rom[6] >> 4) | (rom[7] & 0xF0); /* NES 2.0: low byte is enough here */
    uint32_t off = 16 + ((rom[6] & 4) ? 512 : 0);
    if (p == 0 || off + p + c > size) return "truncated ROM";
    if (m != 0 && m != 1 && m != 2 && m != 3) {
        static char msg[32] = "unsupported mapper ";
        int n = m, k = 19;
        if (n >= 100) msg[k++] = (char)('0' + n / 100);
        if (n >= 10) msg[k++] = (char)('0' + (n / 10) % 10);
        msg[k++] = (char)('0' + n % 10);
        msg[k] = 0;
        return msg;
    }
    if (!M && !(M = calloc(1, sizeof *M))) return "out of memory";
    mapper = m;
    prg = rom + off;
    prg_size = p;
    chr_rom = c ? rom + off + p : NULL;
    chr_size = c;
    chr_is_ram = c == 0;
    battery = (rom[6] & 2) != 0;
    four_screen = (rom[6] & 8) != 0;
    mirror_hdr = (rom[6] & 1) ? 2 : 3;
    mix_tables_init();
    nes_reset();
    return NULL;
}

void nes_reset(void) {
    memset(ram, 0, sizeof ram);
    memset(vram, 0, sizeof vram);
    memset(oam, 0, sizeof oam);
    memset(pal, 0, sizeof pal);
    memset(sq, 0, sizeof sq);
    memset(&tri, 0, sizeof tri);
    memset(&noi, 0, sizeof noi);
    sq[0].ones = 1;
    noi.lfsr = 1;
    noi.period = NOISE_TAB[0];
    frame_mode5 = 0; frame_cyc = 0; dmc_level = 0;
    hp_prev_in = hp_prev_out = 0; sample_acc = 0; sample_phase = 0;
    mmc_shift = 0x10; mmc_ctrl = 0x0C; mmc_chr0 = mmc_chr1 = mmc_prg = 0; bank_reg = 0;
    banks_update();
    ppuctrl = ppumask = ppustatus = oamaddr = ppu_latch = ppu_buf = 0;
    v = t = 0; fine_x = wtog = 0;
    nmi_pending = 0; fdots = 0; cyc = 0; s0_hit_dot = -1;
    pad_strobe = 0;
    A = X = Y = 0; S = 0xFD; P = FI | FU;
    PC = (uint16_t)(prg_ptr[1][0x3FFC] | (prg_ptr[1][0x3FFD] << 8));
}

void nes_unload(void) { free(M); M = NULL; }
int nes_mapper(void) { return mapper; }
int nes_has_battery(void) { return battery; }
void nes_set_line_callback(nes_line_cb_t cb) { line_cb = cb; }

void nes_set_pads(uint8_t p0, uint8_t p1) {
    uint8_t p[2] = {p0, p1};
    for (int i = 0; i < 2; i++) {   /* a real D-pad can't press opposites */
        if ((p[i] & NES_UP) && (p[i] & NES_DOWN)) p[i] &= (uint8_t)~(NES_UP | NES_DOWN);
        if ((p[i] & NES_LEFT) && (p[i] & NES_RIGHT)) p[i] &= (uint8_t)~(NES_LEFT | NES_RIGHT);
        pads[i] = p[i];
    }
}

const int16_t *nes_audio(void) { return audio_buf; }
uint8_t *nes_sram(void) { return sram; }
size_t nes_sram_size(void) { return sizeof sram; }
int nes_sram_dirty(void) { int d = sram_written; sram_written = 0; return d; }
