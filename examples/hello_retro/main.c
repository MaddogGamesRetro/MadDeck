/* Hello Retro - sample MadDeck cartridge.
 *
 * A small arcade shooter: waves of drones swoop in, you (and an optional
 * second player) blast them. Shows off every part of sys_v1: sprites with
 * flipping, rect fills, both pads, a 4-channel software chiptune synth on the
 * audio callback, and a persistent high score.
 *
 * Integer math only (the RP2040 has no FPU). Builds to Wasm with sdk/cart.cmake.
 */
#include "cart_v1.h"
#include "font5x7.h"

static const sys_v1_api_t *S;

#define KEY 0xF81F /* transparent colour (magenta) */
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define ABS(v) ((v) < 0 ? -(v) : (v))
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))

/* ---------------------------------------------------------------- utils -- */

static uint32_t rng_state = 0x12345678u;
static uint32_t rnd(void) {
    uint32_t x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return rng_state = x;
}
static int rnd_range(int lo, int hi) { return lo + (int)(rnd() % (uint32_t)(hi - lo + 1)); }

static const int8_t SINE[64] = {
    0,12,25,37,49,60,71,81,90,98,106,112,117,122,125,126,127,126,125,122,117,112,106,98,90,81,71,60,49,37,25,12,
    0,-12,-25,-37,-49,-60,-71,-81,-90,-98,-106,-112,-117,-122,-125,-126,-127,-126,-125,-122,-117,-112,-106,-98,
    -90,-81,-71,-60,-49,-37,-25,-12};
static int isin(int a) { return SINE[a & 63]; }
static int icos(int a) { return SINE[(a + 16) & 63]; }

/* Text: coalesce horizontal runs so each glyph row is one rect_fill. */
static int text(int x, int y, const char *s, uint16_t c, int scale) {
    for (; *s; s++) {
        const uint8_t *g = font5x7_glyph(*s);
        for (int r = 0; r < 7; r++) {
            int col = 0;
            while (col < 5) {
                if (!(g[r] & (0x10 >> col))) { col++; continue; }
                int start = col;
                while (col < 5 && (g[r] & (0x10 >> col))) col++;
                S->rect_fill((int16_t)(x + start * scale), (int16_t)(y + r * scale),
                             (int16_t)((col - start) * scale), (int16_t)scale, c);
            }
        }
        x += 6 * scale;
    }
    return x;
}
static int text_width(const char *s, int scale) { int n = 0; while (s[n]) n++; return n * 6 * scale; }
static void text_center(int y, const char *s, uint16_t c, int scale) {
    text((SCREEN_WIDTH - text_width(s, scale)) / 2, y, s, c, scale);
}
static void utoa_pad(uint32_t v, char *out, int digits) {
    out[digits] = 0;
    for (int i = digits - 1; i >= 0; i--) { out[i] = (char)('0' + v % 10); v /= 10; }
}

/* -------------------------------------------------------------- sprites -- */

typedef struct { int w, h; uint16_t px[16 * 14]; } sprite_t;

static uint16_t palette(char c) {
    switch (c) {
    case 'W': return RGB(240, 240, 255);
    case 'C': return RGB(80, 230, 255);
    case 'B': return RGB(40, 90, 220);
    case 'R': return RGB(255, 60, 140);
    case 'O': return RGB(255, 150, 40);
    case 'Y': return RGB(255, 240, 80);
    case 'P': return RGB(170, 70, 255);
    case 'M': return RGB(110, 40, 190);
    case 'K': return RGB(20, 10, 40);
    case 'G': return RGB(60, 255, 120);
    case 'L': return RGB(20, 150, 80);
    default:  return KEY;
    }
}

static void sprite_build(sprite_t *s, const char *const *rows, int h) {
    int w = 0;
    while (rows[0][w]) w++;
    s->w = w; s->h = h;
    for (int y = 0; y < h; y++) {
        int ended = 0;
        for (int x = 0; x < w; x++) {
            char c = ended ? '.' : rows[y][x];
            if (!c) { ended = 1; c = '.'; }
            s->px[y * w + x] = palette(c);
        }
    }
}

static const char *const ART_SHIP[] = {
    ".......WW.......",
    "......WCCW......",
    "......WCCW......",
    ".....WWCCWW.....",
    ".....WBBBBW.....",
    "....WWBBBBWW....",
    "...WRWBBBBWRW...",
    "..WRRWWBBWWRRW..",
    ".WRRRRWWWWRRRRW.",
    "WRRRRRRWWRRRRRRW",
    "WWW..OO..OO..WWW",
    ".....Y....Y.....",
};
static const char *const ART_SHIP2[] = { /* player 2: same hull, green trim */
    ".......WW.......",
    "......WYYW......",
    "......WYYW......",
    ".....WWYYWW.....",
    ".....WLLLLW.....",
    "....WWLLLLWW....",
    "...WGWLLLLWGW...",
    "..WGGWWLLWWGGW..",
    ".WGGGGWWWWGGGGW.",
    "WGGGGGGWWGGGGGGW",
    "WWW..OO..OO..WWW",
    ".....Y....Y.....",
};
static const char *const ART_ORB[] = {
    "....PPPP....",
    "..PPMMMMPP..",
    ".PMMMMMMMMP.",
    ".PMMWWWWMMP.",
    "PMMWKKKKWMMP",
    "PMMWKYYKWMMP",
    "PMMWKKKKWMMP",
    ".PMMWWWWMMP.",
    ".PMMMMMMMMP.",
    "..PP.MM.PP..",
    ".P...MM...P.",
    "P..........P",
};
static const char *const ART_DART[] = {
    "OO........OO",
    ".OO......OO.",
    "..OOOOOOOO..",
    "..OYYYYYYO..",
    "...OYRRYO...",
    "...OYRRYO...",
    "....OYYO....",
    "....OYYO....",
    ".....OO.....",
    ".....OO.....",
};
static const char *const ART_JELLY[] = {
    "...GGGGGG...",
    "..GLLLLLLG..",
    ".GLLKLLKLLG.",
    ".GLLLLLLLLG.",
    ".GGGGGGGGGG.",
    ".G.G.GG.G.G.",
    "G..G.G..G..G",
    "...G..G..G..",
};

static sprite_t spr_ship[2], spr_enemy[3];

static void draw_sprite(const sprite_t *s, int x, int y, uint8_t flags) {
    S->blit(s->px, (int16_t)x, (int16_t)y, (int16_t)s->w, (int16_t)s->h, KEY, flags);
}

/* ---------------------------------------------------------------- audio -- */
/* 4 channels: 0 lead (square), 1 bass (triangle), 2 drums (noise/kick), 3 sfx */

static const uint32_t NOTE_OCT9[12] = { /* phase increments for MIDI 120..131 */
    815363807u, 863847862u, 915214929u, 969636440u, 1027294023u, 1088380105u,
    1153098554u, 1221665362u, 1294309365u, 1371273005u, 1452813141u, 1539201906u};
static uint32_t note_inc(int n) { return NOTE_OCT9[n % 12] >> (10 - n / 12); }

typedef struct {
    uint32_t phase, inc;
    int32_t  dinc;      /* per-sample pitch sweep */
    int32_t  env;       /* 16.16 amplitude */
    int32_t  decay;     /* subtracted from env each sample */
    uint8_t  wave;      /* 0 square, 1 triangle, 2 noise */
    uint32_t duty;
    uint16_t lfsr;
    int8_t   pan;       /* -64 (left) .. 64 (right) */
} voice_t;

static voice_t voices[4];
static int music_on;
static uint32_t seq_pos;  /* samples into current step */
static int seq_step;

#define STEP_SAMPLES 5512 /* 16th notes at 120 BPM */

static const uint8_t LEAD[64] = {
    69,0,72,0,76,0,72,76, 81,0,79,0,76,0,72,0,
    77,0,76,0,72,0,69,72, 77,0,81,0,79,0,77,76,
    76,0,72,0,67,0,72,76, 79,0,76,0,72,0,79,0,
    79,0,77,0,74,0,71,74, 79,0,83,0,81,0,79,0};
static const uint8_t BASS_ROOT[4] = {45, 41, 48, 43}; /* Am F C G */

static void voice_trigger(int ch, uint8_t wave, uint32_t inc, int32_t dinc, int amp, int len_samples) {
    voice_t *v = &voices[ch];
    v->wave = wave; v->inc = inc; v->dinc = dinc;
    v->env = amp << 16;
    v->decay = len_samples > 0 ? (amp << 16) / len_samples : 0;
    v->duty = 0x40000000u;
    if (!v->lfsr) v->lfsr = 0xACE1u;
}

static void sequencer_step(void) {
    int s = seq_step;
    if (LEAD[s]) voice_trigger(0, 0, note_inc(LEAD[s]), 0, 2400, STEP_SAMPLES * 2);
    if ((s & 1) == 0) {
        int root = BASS_ROOT[s / 16];
        voice_trigger(1, 1, note_inc((s & 2) ? root + 12 : root), 0, 3600, STEP_SAMPLES * 2);
    }
    int d = s & 15;
    if (d == 0 || d == 8 || d == 10)
        voice_trigger(2, 0, note_inc(40), -(int32_t)(note_inc(40) / 3000), 3200, 3000);  /* kick */
    else if (d == 4 || d == 12)
        voice_trigger(2, 2, note_inc(100), 0, 2600, 4500);                               /* snare */
    else if ((d & 1) == 0)
        voice_trigger(2, 2, note_inc(118), 0, 900, 1200);                                /* hat */
    seq_step = (seq_step + 1) & 63;
}

enum { SFX_SHOOT, SFX_BOOM, SFX_DIE, SFX_START, SFX_HIT };
static int sfx_pending = -1;

static void sfx(int id) { if (id > sfx_pending) sfx_pending = id; }

static void sfx_start(int id) {
    switch (id) {
    case SFX_SHOOT: voice_trigger(3, 0, note_inc(96), -(int32_t)(note_inc(96) / 2500), 1800, 2600); break;
    case SFX_HIT:   voice_trigger(3, 0, note_inc(84), -(int32_t)(note_inc(84) / 1800), 2200, 1800); break;
    case SFX_BOOM:  voice_trigger(3, 2, note_inc(90), -(int32_t)(note_inc(90) / 14000), 3400, 11000); break;
    case SFX_DIE:   voice_trigger(3, 2, note_inc(80), -(int32_t)(note_inc(80) / 40000), 4200, 40000); break;
    case SFX_START: voice_trigger(3, 0, note_inc(60), (int32_t)(note_inc(60) / 3000), 2600, 16000); break;
    }
}

static int voice_sample(voice_t *v) {
    if (v->env <= 0) return 0;
    int amp = v->env >> 16, out;
    uint32_t prev = v->phase;
    v->phase += v->inc;
    switch (v->wave) {
    case 0: out = v->phase < v->duty ? amp : -amp; break;
    case 1: {
        int t = (int)(v->phase >> 17);                 /* 0..32767 */
        int tri = t < 16384 ? t * 2 - 16384 : (32767 - t) * 2 - 16384;
        out = (tri * amp) >> 14;
        break;
    }
    default:
        if (v->phase < prev) { /* wrapped: clock the LFSR */
            uint16_t bit = (uint16_t)(((v->lfsr >> 0) ^ (v->lfsr >> 1)) & 1);
            v->lfsr = (uint16_t)((v->lfsr >> 1) | (bit << 14));
        }
        out = (v->lfsr & 1) ? amp : -amp;
        break;
    }
    v->env -= v->decay;
    if (v->dinc) {
        int64_t ni = (int64_t)v->inc + v->dinc;
        v->inc = ni < 200000 ? 200000u : (uint32_t)ni;
    }
    return out;
}

static void audio_cb(int16_t *buf, size_t frames) {
    if (sfx_pending >= 0) { sfx_start(sfx_pending); sfx_pending = -1; }
    for (size_t i = 0; i < frames; i++) {
        if (music_on && seq_pos-- == 0) { seq_pos = STEP_SAMPLES - 1; sequencer_step(); }
        int l = 0, r = 0;
        for (int c = 0; c < 4; c++) {
            if (c < 3 && !music_on) continue;
            int s = voice_sample(&voices[c]);
            l += (s * (64 - voices[c].pan)) >> 6;
            r += (s * (64 + voices[c].pan)) >> 6;
        }
        buf[2 * i]     = (int16_t)MAX(-32767, MIN(32767, l));
        buf[2 * i + 1] = (int16_t)MAX(-32767, MIN(32767, r));
    }
}

/* ----------------------------------------------------------------- game -- */

enum { ST_TITLE, ST_PLAY, ST_OVER };
enum { E_ENTER, E_FORM, E_DIVE };

#define MAX_ENEMIES 24
#define MAX_PSHOTS 12
#define MAX_ESHOTS 16
#define MAX_PARTS 96
#define NSTARS 48
#define FP 4 /* subpixel bits */

typedef struct { int active, alive, x, y, lives, respawn, invuln, cooldown; uint16_t prev; } player_t;
typedef struct { int active, type, mode, x, y, sx, sy, t, phase, hp, flash; } enemy_t;
typedef struct { int active, x, y, vx, vy, owner; } shot_t;
typedef struct { int life, x, y, vx, vy; uint16_t c; } part_t;
typedef struct { int x, y, speed; uint16_t c; } star_t;

static int state, frame, wave, wave_timer, state_timer, sway;
static uint32_t score, hiscore, next_life;
static int new_high;
static player_t players[2];
static enemy_t enemies[MAX_ENEMIES];
static shot_t pshots[MAX_PSHOTS], eshots[MAX_ESHOTS];
static part_t parts[MAX_PARTS];
static star_t stars[NSTARS];
static int shake;

#define SAVE_MAGIC 0x31535248u /* "HRS1" */

static void load_hiscore(void) {
    uint32_t rec[2] = {0, 0};
    if (S->save_read(0, rec, sizeof rec) == (int32_t)sizeof rec && rec[0] == SAVE_MAGIC) hiscore = rec[1];
}
static void save_hiscore(void) {
    uint32_t rec[2] = {SAVE_MAGIC, hiscore};
    S->save_write(0, rec, sizeof rec);
}

static void burst(int x, int y, int n, uint16_t c) {
    for (int i = 0; i < MAX_PARTS && n > 0; i++) {
        part_t *p = &parts[i];
        if (p->life > 0) continue;
        int a = rnd_range(0, 63), sp = rnd_range(8, 40);
        p->x = x << FP; p->y = y << FP;
        p->vx = icos(a) * sp / 127; p->vy = isin(a) * sp / 127;
        p->life = rnd_range(14, 34);
        p->c = (rnd() & 3) ? c : RGB(255, 255, 255);
        n--;
    }
}

static void spawn_wave(void) {
    wave++;
    int rows = MIN(2 + wave / 2, 4), cols = MIN(4 + wave, 8), n = 0;
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols && n < MAX_ENEMIES; c++, n++) {
            enemy_t *e = &enemies[n];
            e->active = 1;
            e->type = (r + wave) % 3;
            e->hp = e->type == 2 ? 2 : 1;
            e->mode = E_ENTER;
            e->sx = (SCREEN_WIDTH / 2) - cols * 14 + c * 28 + 2;
            e->sy = 34 + r * 22;
            e->x = ((c & 1) ? SCREEN_WIDTH + 20 : -32) * (1 << FP);
            e->y = (-20 - r * 18 - c * 6) * (1 << FP);
            e->t = -(r * cols + c) * 4;   /* staggered entry */
            e->phase = rnd_range(0, 63);
            e->flash = 0;
        }
    wave_timer = 90;
}

static void reset_game(void) {
    for (int i = 0; i < MAX_ENEMIES; i++) enemies[i].active = 0;
    for (int i = 0; i < MAX_PSHOTS; i++) pshots[i].active = 0;
    for (int i = 0; i < MAX_ESHOTS; i++) eshots[i].active = 0;
    for (int i = 0; i < 2; i++) {
        player_t *p = &players[i];
        p->active = (i == 0); p->alive = (i == 0); p->lives = 3;
        p->x = (SCREEN_WIDTH / 2 - 8 + i * 40) << FP; p->y = 210 << FP;
        p->invuln = 120; p->respawn = 0; p->cooldown = 0;
    }
    score = 0; next_life = 10000; wave = 0; new_high = 0;
    spawn_wave();
}

static void player_join(int i) {
    player_t *p = &players[i];
    p->active = 1; p->alive = 1; p->lives = 3; p->invuln = 120;
    p->x = (SCREEN_WIDTH / 2 - 8 + i * 40) << FP; p->y = 210 << FP;
    sfx(SFX_START);
}

static void add_score(uint32_t pts) {
    score += pts;
    if (score >= next_life) {
        next_life += 10000;
        for (int i = 0; i < 2; i++) if (players[i].active) players[i].lives++;
        sfx(SFX_START);
    }
}

static void fire_enemy_shot(enemy_t *e) {
    /* aim loosely at the nearest live player */
    int tx = SCREEN_WIDTH / 2;
    for (int i = 0; i < 2; i++) if (players[i].alive) { tx = (players[i].x >> FP) + 8; break; }
    for (int i = 0; i < MAX_ESHOTS; i++) {
        shot_t *s = &eshots[i];
        if (s->active) continue;
        s->active = 1;
        s->x = e->x + (6 << FP); s->y = e->y + (10 << FP);
        int dx = tx - (e->x >> FP);
        s->vx = MAX(-20, MIN(20, dx / 4));
        s->vy = 28 + wave * 2;
        return;
    }
}

static void update_enemies(void) {
    sway = isin(frame / 2) / 6;
    int alive = 0;
    for (int i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *e = &enemies[i];
        if (!e->active) continue;
        alive++;
        e->t++;
        if (e->flash) e->flash--;
        if (e->t < 0) continue;
        int tx = (e->sx + sway) << FP, ty = e->sy << FP;
        switch (e->mode) {
        case E_ENTER:
            e->x += (tx - e->x) / 12 + isin(e->t + e->phase) / 6;
            e->y += (ty - e->y) / 12;
            if (ABS(tx - e->x) < (3 << FP) && ABS(ty - e->y) < (3 << FP)) e->mode = E_FORM;
            break;
        case E_FORM:
            e->x = tx; e->y = ty + (isin(frame + e->phase) >> 4);
            if ((int)(rnd() % 1000u) < 2 + wave) { e->mode = E_DIVE; e->t = 0; }
            break;
        case E_DIVE:
            e->y += (20 + wave * 2);
            e->x += isin(e->t * 2 + e->phase) / 3;
            if (e->t % 40 == 20) fire_enemy_shot(e);
            if ((e->y >> FP) > SCREEN_HEIGHT + 10) { e->y = -20 * (1 << FP); e->mode = E_ENTER; }
            break;
        }
        if (e->mode == E_FORM && (int)(rnd() % 4000u) < 3 + wave) fire_enemy_shot(e);
    }
    if (alive == 0 && wave_timer == 0) spawn_wave();
}

static int hit(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
    return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

static void kill_player(player_t *p) {
    p->alive = 0; p->respawn = 90;
    burst((p->x >> FP) + 8, (p->y >> FP) + 6, 40, RGB(255, 200, 80));
    shake = 16;
    sfx(SFX_DIE);
}

static void update_players(void) {
    for (int i = 0; i < 2; i++) {
        player_t *p = &players[i];
        uint16_t pad = S->pad((uint8_t)i);
        uint16_t pressed = pad & (uint16_t)~p->prev;
        p->prev = pad;
        if (!p->active) {
            if (pressed & PAD_START) player_join(i);
            continue;
        }
        if (!p->alive) {
            if (p->lives > 0 && --p->respawn <= 0) {
                p->lives--;
                if (p->lives > 0) {
                    p->alive = 1; p->invuln = 120;
                    p->x = (SCREEN_WIDTH / 2 - 8) << FP; p->y = 210 << FP;
                }
            }
            continue;
        }
        int sp = (pad & (PAD_Y | PAD_X)) ? 24 : 40; /* hold Y/X to slow down */
        if (pad & PAD_LEFT)  p->x -= sp;
        if (pad & PAD_RIGHT) p->x += sp;
        if (pad & PAD_UP)    p->y -= sp;
        if (pad & PAD_DOWN)  p->y += sp;
        p->x = MAX(0, MIN((SCREEN_WIDTH - 16) << FP, p->x));
        p->y = MAX(120 << FP, MIN((SCREEN_HEIGHT - 14) << FP, p->y));
        if (p->invuln) p->invuln--;
        if (p->cooldown) p->cooldown--;
        if ((pad & (PAD_A | PAD_B)) && !p->cooldown) {
            for (int s = 0; s < MAX_PSHOTS; s++) {
                if (pshots[s].active) continue;
                pshots[s] = (shot_t){1, p->x + (7 << FP), p->y - (4 << FP), 0, -96, i};
                p->cooldown = 7;
                sfx(SFX_SHOOT);
                break;
            }
        }
    }
}

static void update_shots_and_collisions(void) {
    for (int i = 0; i < MAX_PSHOTS; i++) {
        shot_t *s = &pshots[i];
        if (!s->active) continue;
        s->y += s->vy;
        if (s->y < -(8 << FP)) { s->active = 0; continue; }
        int sx = s->x >> FP, sy = s->y >> FP;
        for (int e = 0; e < MAX_ENEMIES; e++) {
            enemy_t *en = &enemies[e];
            if (!en->active || en->t < 0) continue;
            const sprite_t *sp = &spr_enemy[en->type];
            if (!hit(sx, sy, 2, 6, en->x >> FP, en->y >> FP, sp->w, sp->h)) continue;
            s->active = 0;
            if (--en->hp > 0) { en->flash = 6; sfx(SFX_HIT); break; }
            en->active = 0;
            add_score((uint32_t)(100 + en->type * 50) * (en->mode == E_DIVE ? 2u : 1u));
            static const uint16_t cols[3] = {RGB(170, 70, 255), RGB(255, 150, 40), RGB(60, 255, 120)};
            burst((en->x >> FP) + 6, (en->y >> FP) + 5, 18, cols[en->type]);
            sfx(SFX_BOOM);
            break;
        }
    }
    for (int i = 0; i < MAX_ESHOTS; i++) {
        shot_t *s = &eshots[i];
        if (!s->active) continue;
        s->x += s->vx; s->y += s->vy;
        if ((s->y >> FP) > SCREEN_HEIGHT || s->x < 0 || (s->x >> FP) > SCREEN_WIDTH) { s->active = 0; continue; }
        for (int p = 0; p < 2; p++) {
            player_t *pl = &players[p];
            if (!pl->alive || pl->invuln) continue;
            if (hit(s->x >> FP, s->y >> FP, 3, 3, (pl->x >> FP) + 4, (pl->y >> FP) + 3, 8, 8)) {
                s->active = 0; kill_player(pl);
            }
        }
    }
    for (int e = 0; e < MAX_ENEMIES; e++) { /* ramming */
        enemy_t *en = &enemies[e];
        if (!en->active || en->t < 0) continue;
        for (int p = 0; p < 2; p++) {
            player_t *pl = &players[p];
            if (!pl->alive || pl->invuln) continue;
            if (hit(en->x >> FP, en->y >> FP, 12, 10, (pl->x >> FP) + 3, (pl->y >> FP) + 2, 10, 9)) {
                en->active = 0;
                burst((en->x >> FP) + 6, (en->y >> FP) + 5, 12, RGB(255, 255, 255));
                kill_player(pl);
            }
        }
    }
}

static void update_fx(void) {
    for (int i = 0; i < NSTARS; i++) {
        stars[i].y += stars[i].speed;
        if ((stars[i].y >> FP) >= SCREEN_HEIGHT) { stars[i].y = 0; stars[i].x = rnd_range(0, SCREEN_WIDTH - 1); }
    }
    for (int i = 0; i < MAX_PARTS; i++) {
        part_t *p = &parts[i];
        if (p->life <= 0) continue;
        p->life--; p->x += p->vx; p->y += p->vy; p->vy += 1;
    }
    if (shake) shake--;
}

/* ----------------------------------------------------------------- draw -- */

static void draw_world(int ox, int oy) {
    S->clear(RGB(4, 2, 16));
    for (int i = 0; i < NSTARS; i++)
        S->pset((int16_t)(stars[i].x + ox), (int16_t)((stars[i].y >> FP) + oy), stars[i].c);
    for (int i = 0; i < MAX_PARTS; i++) {
        part_t *p = &parts[i];
        if (p->life > 0) S->rect_fill((int16_t)((p->x >> FP) + ox), (int16_t)((p->y >> FP) + oy), 2, 2, p->c);
    }
    for (int i = 0; i < MAX_ENEMIES; i++) {
        enemy_t *e = &enemies[i];
        if (!e->active || e->t < 0) continue;
        int x = (e->x >> FP) + ox, y = (e->y >> FP) + oy;
        if (e->flash & 2) S->rect_fill((int16_t)x, (int16_t)y, 12, 10, RGB(255, 255, 255));
        else draw_sprite(&spr_enemy[e->type], x, y,
                         (uint8_t)((e->mode == E_DIVE ? BLIT_FLIP_V : 0) | (((frame >> 4) & 1) ? BLIT_FLIP_H : 0)));
    }
    for (int i = 0; i < MAX_PSHOTS; i++)
        if (pshots[i].active)
            S->rect_fill((int16_t)((pshots[i].x >> FP) + ox), (int16_t)((pshots[i].y >> FP) + oy), 2, 6,
                         pshots[i].owner ? RGB(140, 255, 140) : RGB(120, 240, 255));
    for (int i = 0; i < MAX_ESHOTS; i++)
        if (eshots[i].active)
            S->rect_fill((int16_t)((eshots[i].x >> FP) + ox), (int16_t)((eshots[i].y >> FP) + oy), 3, 3,
                         (frame & 4) ? RGB(255, 80, 80) : RGB(255, 220, 80));
    for (int i = 0; i < 2; i++) {
        player_t *p = &players[i];
        if (!p->alive || ((p->invuln >> 2) & 1)) continue;
        draw_sprite(&spr_ship[i], (p->x >> FP) + ox, (p->y >> FP) + oy, BLIT_NONE);
    }
}

static void draw_hud(void) {
    char buf[12];
    utoa_pad(score, buf, 7);
    text(6, 4, buf, RGB(240, 240, 255), 1);
    text(118, 4, "HI", RGB(255, 60, 140), 1);
    utoa_pad(hiscore, buf, 7);
    text(136, 4, buf, RGB(240, 240, 255), 1);
    text(250, 4, "WAVE", RGB(80, 230, 255), 1);
    utoa_pad((uint32_t)wave, buf, 2);
    text(280, 4, buf, RGB(240, 240, 255), 1);
    for (int i = 0; i < 2; i++) {
        player_t *p = &players[i];
        int x = i ? SCREEN_WIDTH - 60 : 6;
        if (!p->active) {
            if (i && (frame & 32)) text(x - 24, 230, "2P PRESS START", RGB(120, 110, 170), 1);
            continue;
        }
        for (int l = 0; l < MIN(p->lives - (p->alive ? 1 : 0), 6); l++)
            S->rect_fill((int16_t)(x + l * 8), 232, 6, 5, i ? RGB(60, 255, 120) : RGB(255, 60, 140));
    }
}

static void draw_title(void) {
    draw_world(0, 0);
    static const uint16_t cyc[6] = {RGB(255, 60, 140), RGB(255, 150, 40), RGB(255, 240, 80),
                                    RGB(60, 255, 120), RGB(80, 230, 255), RGB(170, 70, 255)};
    const char *word1 = "HELLO", *word2 = "RETRO";
    int x = (SCREEN_WIDTH - text_width(word1, 5)) / 2;
    for (int i = 0; word1[i]; i++) {
        char ch[2] = {word1[i], 0};
        text(x + i * 30, 40 + isin(frame * 2 + i * 8) / 24, ch, cyc[(i + frame / 6) % 6], 5);
    }
    x = (SCREEN_WIDTH - text_width(word2, 5)) / 2;
    for (int i = 0; word2[i]; i++) {
        char ch[2] = {word2[i], 0};
        text(x + i * 30, 90 + isin(frame * 2 + i * 8 + 20) / 24, ch, cyc[(i + 3 + frame / 6) % 6], 5);
    }
    draw_sprite(&spr_ship[0], SCREEN_WIDTH / 2 - 8, 150 + isin(frame) / 32, BLIT_NONE);
    if ((frame >> 5) & 1) text_center(180, "PRESS START", RGB(240, 240, 255), 2);
    char buf[12];
    utoa_pad(hiscore, buf, 7);
    text(104, 210, "HI-SCORE", RGB(255, 60, 140), 1);
    text(160, 210, buf, RGB(240, 240, 255), 1);
    text_center(226, "A/B FIRE  Y/X SLOW  2P: START", RGB(120, 110, 170), 1);
}

/* -------------------------------------------------------------- entry ---- */

void cart_init(const sys_v1_api_t *sys) {
    S = sys;
    rng_state = S->rand32() | 1u;
    sprite_build(&spr_ship[0], ART_SHIP, 12);
    sprite_build(&spr_ship[1], ART_SHIP2, 12);
    sprite_build(&spr_enemy[0], ART_ORB, 12);
    sprite_build(&spr_enemy[1], ART_DART, 10);
    sprite_build(&spr_enemy[2], ART_JELLY, 8);
    for (int i = 0; i < NSTARS; i++) {
        stars[i].x = rnd_range(0, SCREEN_WIDTH - 1);
        stars[i].y = rnd_range(0, SCREEN_HEIGHT - 1) << FP;
        stars[i].speed = 4 + (i % 3) * 8;
        stars[i].c = i % 3 == 2 ? RGB(240, 240, 255) : i % 3 == 1 ? RGB(130, 130, 190) : RGB(70, 60, 120);
    }
    voices[0].pan = -20; voices[1].pan = 0; voices[2].pan = 10; voices[3].pan = 20;
    load_hiscore();
    music_on = 1;
    state = ST_TITLE;
    S->set_audio_callback(audio_cb);
}

void cart_update(void) {
    frame++;
    update_fx();
    switch (state) {
    case ST_TITLE: {
        uint16_t pad = S->pad(0) | S->pad(1);
        static uint16_t prev = 0xFFFF;
        if ((pad & ~prev) & (PAD_START | PAD_A)) {
            reset_game();
            if ((S->pad(1) & ~prev) & PAD_START) player_join(1);
            state = ST_PLAY; sfx(SFX_START);
        }
        prev = pad;
        draw_title();
        break;
    }
    case ST_PLAY: {
        if (wave_timer) wave_timer--;
        update_players();
        update_enemies();
        update_shots_and_collisions();
        int ox = shake ? rnd_range(-shake / 4, shake / 4) : 0, oy = shake ? rnd_range(-shake / 4, shake / 4) : 0;
        draw_world(ox, oy);
        draw_hud();
        if (wave_timer > 30) {
            char buf[12] = "WAVE ";
            utoa_pad((uint32_t)wave, buf + 5, 2);
            text_center(110, buf, RGB(255, 240, 80), 3);
        }
        int any = 0;
        for (int i = 0; i < 2; i++) if (players[i].active && (players[i].alive || players[i].lives > 0)) any = 1;
        if (!any) {
            state = ST_OVER; state_timer = 0; music_on = 0;
            if (score > hiscore) { hiscore = score; new_high = 1; save_hiscore(); }
        }
        break;
    }
    case ST_OVER: {
        state_timer++;
        draw_world(0, 0);
        draw_hud();
        text_center(90, "GAME OVER", RGB(255, 60, 140), 4);
        if (new_high && (frame & 16)) text_center(136, "NEW HIGH SCORE!", RGB(255, 240, 80), 2);
        uint16_t pad = S->pad(0) | S->pad(1);
        if (state_timer > 90) {
            if (frame & 32) text_center(170, "PRESS START", RGB(240, 240, 255), 1);
            if (pad & PAD_START) { state = ST_TITLE; music_on = 1; seq_step = 0; seq_pos = 0; }
        }
        break;
    }
    }
    S->flip();
}
