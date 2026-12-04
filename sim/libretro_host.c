/* libretro_host.c - minimal libretro frontend for 16-bit ROMs. */
#include "libretro_host.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cart_format.h"
#include "cart_v1.h"
#include "gfx.h"
#include "libretro.h"
#include "platform.h"

/* Open-source cores first; any libretro core for the system works. */
static const char *const SNES_CORES[] = {
    "bsnes_mercury_performance", "bsnes_mercury_balanced", "bsnes_mercury_accuracy",
    "bsnes", "bsnes_hd_beta", "snes9x", "snes9x2010", NULL};
static const char *const GENESIS_CORES[] = {
    "blastem", "clownmdemu", "genesis_plus_gx", "picodrive", NULL};

/* ----------------------------------------------------------- core state -- */

static void *g_dl;
static struct {
    void (*init)(void);
    void (*deinit)(void);
    void (*get_system_info)(struct retro_system_info *);
    void (*get_system_av_info)(struct retro_system_av_info *);
    void (*set_environment)(retro_environment_t);
    void (*set_video_refresh)(retro_video_refresh_t);
    void (*set_audio_sample)(retro_audio_sample_t);
    void (*set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*set_input_poll)(retro_input_poll_t);
    void (*set_input_state)(retro_input_state_t);
    void (*run)(void);
    bool (*load_game)(const struct retro_game_info *);
    void (*unload_game)(void);
    void *(*get_memory_data)(unsigned);
    size_t (*get_memory_size)(unsigned);
} C;

static enum retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
static const uint16_t *g_pads;
static char g_save_path[512], g_core_name[64], g_sys_dir[512];
static uint8_t *g_rom;
static double g_core_rate = 32040.0, g_core_fps = 60.0;
static uint8_t *g_sram_shadow;
static size_t g_sram_size;
static int g_frame;

/* audio: core rate -> 44.1 kHz, exactly AUDIO_FRAMES_PER_TICK per frame */
static int16_t g_in[16384 * 2];
static size_t g_in_n;
static int16_t g_out[AUDIO_FRAMES_PER_TICK * 2];

/* --------------------------------------------------------------- callbacks */

static void log_cb(enum retro_log_level level, const char *fmt, ...) {
    if (level < RETRO_LOG_WARN) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[core] ");
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

/* Core options: we always use each option's default (its first value). */
#define MAX_VARS 96
static struct { char key[64]; char value[64]; } g_vars[MAX_VARS];
static int g_nvars;

static void set_variables(const struct retro_variable *v) {
    g_nvars = 0;
    for (; v && v->key && g_nvars < MAX_VARS; v++) {
        const char *semi = v->value ? strchr(v->value, ';') : NULL;
        if (!semi) continue;
        semi++;
        while (*semi == ' ') semi++;
        size_t n = strcspn(semi, "|");
        if (n >= sizeof g_vars[0].value) n = sizeof g_vars[0].value - 1;
        snprintf(g_vars[g_nvars].key, sizeof g_vars[0].key, "%s", v->key);
        memcpy(g_vars[g_nvars].value, semi, n);
        g_vars[g_nvars].value[n] = 0;
        g_nvars++;
    }
}

static bool env_cb(unsigned cmd, void *data) {
    if (getenv("MADDECK_LRDEBUG")) fprintf(stderr, "env %u\n", cmd & 0xFFFF);
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        enum retro_pixel_format f = *(const enum retro_pixel_format *)data;
        if (f != RETRO_PIXEL_FORMAT_0RGB1555 && f != RETRO_PIXEL_FORMAT_XRGB8888 && f != RETRO_PIXEL_FORMAT_RGB565)
            return false;
        g_fmt = f;
        return true;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = g_sys_dir;
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = log_cb;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *var = data;
        var->value = NULL;
        for (int i = 0; i < g_nvars; i++)
            if (var->key && !strcmp(var->key, g_vars[i].key)) { var->value = g_vars[i].value; return true; }
        return false;
    }
    case RETRO_ENVIRONMENT_SET_VARIABLES:
        set_variables(data);
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *(unsigned *)data = 0; return true;
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
        return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
        const struct retro_system_av_info *av = data;
        g_core_rate = av->timing.sample_rate;
        g_core_fps = av->timing.fps;
        return true;
    }
    default:
        return false;
    }
}

static inline uint16_t px_to_565(const void *row, unsigned x) {
    switch (g_fmt) {
    case RETRO_PIXEL_FORMAT_XRGB8888: {
        uint32_t c = ((const uint32_t *)row)[x];
        return RGB565((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
    }
    case RETRO_PIXEL_FORMAT_RGB565:
        return ((const uint16_t *)row)[x];
    default: {
        uint16_t c = ((const uint16_t *)row)[x];   /* 0RGB1555 */
        return (uint16_t)(((c & 0x7C00) << 1) | ((c & 0x03E0) << 1) | ((c & 0x0200) >> 4) | (c & 0x001F));
    }
    }
}

/* Fit the core's frame into 320x240: centre it, halve hi-res modes. */
static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data) return;  /* frame dupe: keep the previous picture */
    unsigned sx = w > SCREEN_WIDTH ? 2 : 1, sy = h > SCREEN_HEIGHT ? 2 : 1;
    unsigned ow = w / sx, oh = h / sy;
    if (ow > SCREEN_WIDTH) ow = SCREEN_WIDTH;
    if (oh > SCREEN_HEIGHT) oh = SCREEN_HEIGHT;
    int ox = (SCREEN_WIDTH - (int)ow) / 2, oy = (SCREEN_HEIGHT - (int)oh) / 2;
    if (g_frame < 2 || ox || oy) {   /* borders */
        gfx_rect_fill(0, 0, SCREEN_WIDTH, oy, 0);
        gfx_rect_fill(0, oy + (int)oh, SCREEN_WIDTH, SCREEN_HEIGHT - oy - (int)oh, 0);
        gfx_rect_fill(0, oy, ox, (int)oh, 0);
        gfx_rect_fill(ox + (int)ow, oy, SCREEN_WIDTH - ox - (int)ow, (int)oh, 0);
    }
    fb_pixel_t *fb = gfx_framebuffer();
    for (unsigned y = 0; y < oh; y++) {
        const uint8_t *row = (const uint8_t *)data + (size_t)(y * sy) * pitch;
        fb_pixel_t *dst = fb + (oy + (int)y) * SCREEN_WIDTH + ox;
        for (unsigned x = 0; x < ow; x++) dst[x] = fb_from565(px_to_565(row, x * sx));
    }
}

static size_t audio_batch_cb(const int16_t *data, size_t frames) {
    size_t room = sizeof g_in / 4 - g_in_n;
    size_t n = frames < room ? frames : room;
    memcpy(g_in + g_in_n * 2, data, n * 4);
    g_in_n += n;
    return frames;
}
static void audio_sample_cb(int16_t l, int16_t r) { int16_t s[2] = {l, r}; audio_batch_cb(s, 1); }

static void input_poll_cb(void) {}

/* The RetroPad joypad IDs 0-11 (B Y Select Start Up Down Left Right A X L R)
 * are exactly the cart_pad_button_t bit positions. */
static int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id) {
    (void)index;
    if (port >= MAX_PLAYERS || (device & RETRO_DEVICE_MASK) != RETRO_DEVICE_JOYPAD) return 0;
    uint16_t p = g_pads[port];
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return (int16_t)(p & 0x0FFF);
    return id < 12 ? (int16_t)((p >> id) & 1) : 0;
}

/* Linear resample whatever the core produced this frame to exactly 735 frames. */
static void resample_frame(void) {
    if (g_in_n == 0) { memset(g_out, 0, sizeof g_out); return; }
    for (int i = 0; i < AUDIO_FRAMES_PER_TICK; i++) {
        uint64_t pos = (uint64_t)i * (g_in_n << 16) / AUDIO_FRAMES_PER_TICK;
        size_t k = (size_t)(pos >> 16);
        uint32_t f = (uint32_t)(pos & 0xFFFF);
        size_t k1 = k + 1 < g_in_n ? k + 1 : k;
        for (int c = 0; c < 2; c++)
            g_out[i * 2 + c] = (int16_t)((g_in[k * 2 + c] * (int32_t)(65536 - f) + g_in[k1 * 2 + c] * (int32_t)f) >> 16);
    }
    g_in_n = 0;
}

/* ---------------------------------------------------------------- loading */

static void *find_core(int kind, const char *explicit_path) {
    if (explicit_path) {
        void *h = dlopen(explicit_path, RTLD_NOW | RTLD_LOCAL);
        if (h) snprintf(g_core_name, sizeof g_core_name, "%s", strrchr(explicit_path, '/') ? strrchr(explicit_path, '/') + 1 : explicit_path);
        else fprintf(stderr, "dlopen %s: %s\n", explicit_path, dlerror());
        return h;
    }
    char dirs[8][256];
    int nd = 0;
    const char *env = getenv("MADDECK_CORES");
    if (env) snprintf(dirs[nd++], sizeof dirs[0], "%s", env);
    snprintf(dirs[nd++], sizeof dirs[0], "cores");
#ifdef _WIN32
    const char *appdata = getenv("APPDATA"), *profile = getenv("USERPROFILE");
    if (appdata) snprintf(dirs[nd++], sizeof dirs[0], "%s/RetroArch/cores", appdata);
    if (profile) snprintf(dirs[nd++], sizeof dirs[0], "%s/AppData/Roaming/RetroArch/cores", profile);
    snprintf(dirs[nd++], sizeof dirs[0], "C:/RetroArch-Win64/cores");
    snprintf(dirs[nd++], sizeof dirs[0], "C:/RetroArch/cores");
#else
    const char *home = getenv("HOME");
    if (home) snprintf(dirs[nd++], sizeof dirs[0], "%s/.config/retroarch/cores", home);
    snprintf(dirs[nd++], sizeof dirs[0], "/usr/lib/x86_64-linux-gnu/libretro");
    snprintf(dirs[nd++], sizeof dirs[0], "/usr/lib/aarch64-linux-gnu/libretro");
    snprintf(dirs[nd++], sizeof dirs[0], "/usr/lib/libretro");
#endif
    const char *const *names = kind == ROM_SNES ? SNES_CORES : GENESIS_CORES;
    for (int i = 0; names[i]; i++)
        for (int d = 0; d < nd; d++) {
            char path[1024];
            snprintf(path, sizeof path, "%.250s/%.60s_libretro." LIBRETRO_EXT, dirs[d], names[i]);
            void *h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
            if (h) { snprintf(g_core_name, sizeof g_core_name, "%s", names[i]); return h; }
        }
    return NULL;
}

#define SYM(field, name) do { *(void **)&C.field = dlsym(g_dl, name); if (!C.field) return "core is missing " name; } while (0)

const char *lr_start(const char *rom_path, const char *core_path, const char *save_path, const uint16_t *pads) {
    static char err[160];
    lr_stop();
    int kind = rom_kind(rom_path);
    if (kind != ROM_SNES && kind != ROM_GENESIS) return "not a SNES/Genesis ROM";
    g_dl = find_core(kind, core_path);
    if (!g_dl) {
        snprintf(err, sizeof err, "NO %s CORE INSTALLED (SEE README)", rom_kind_name(kind));
        return err;
    }
    SYM(init, "retro_init"); SYM(deinit, "retro_deinit");
    SYM(get_system_info, "retro_get_system_info"); SYM(get_system_av_info, "retro_get_system_av_info");
    SYM(set_environment, "retro_set_environment"); SYM(set_video_refresh, "retro_set_video_refresh");
    SYM(set_audio_sample, "retro_set_audio_sample"); SYM(set_audio_sample_batch, "retro_set_audio_sample_batch");
    SYM(set_input_poll, "retro_set_input_poll"); SYM(set_input_state, "retro_set_input_state");
    SYM(run, "retro_run"); SYM(load_game, "retro_load_game"); SYM(unload_game, "retro_unload_game");
    SYM(get_memory_data, "retro_get_memory_data"); SYM(get_memory_size, "retro_get_memory_size");

    g_pads = pads;
    snprintf(g_save_path, sizeof g_save_path, "%s", save_path);
    snprintf(g_sys_dir, sizeof g_sys_dir, "%s", save_path);
    char *slash = strrchr(g_sys_dir, '/');
    if (slash) *slash = 0; else strcpy(g_sys_dir, ".");
    g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
    g_in_n = 0; g_frame = 0;

    C.set_environment(env_cb);
    C.init();
    C.set_video_refresh(video_cb);
    C.set_audio_sample(audio_sample_cb);
    C.set_audio_sample_batch(audio_batch_cb);
    C.set_input_poll(input_poll_cb);
    C.set_input_state(input_state_cb);

    struct retro_system_info si = {0};
    C.get_system_info(&si);
    struct retro_game_info gi = { .path = rom_path };
    if (!si.need_fullpath) {
        FILE *f = fopen(rom_path, "rb");
        if (!f) return "cannot read ROM";
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        g_rom = malloc((size_t)n);
        if (!g_rom || fread(g_rom, 1, (size_t)n, f) != (size_t)n) { fclose(f); return "cannot read ROM"; }
        fclose(f);
        gi.data = g_rom;
        gi.size = (size_t)n;
    }
    if (!C.load_game(&gi)) { C.deinit(); dlclose(g_dl); g_dl = NULL; return "core rejected the ROM"; }

    struct retro_system_av_info av = {0};
    C.get_system_av_info(&av);
    g_core_rate = av.timing.sample_rate > 0 ? av.timing.sample_rate : 32040.0;
    g_core_fps = av.timing.fps > 0 ? av.timing.fps : 60.0;

    /* battery save */
    g_sram_size = C.get_memory_size(RETRO_MEMORY_SAVE_RAM);
    uint8_t *sram = C.get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (g_sram_size && sram) {
        FILE *f = fopen(g_save_path, "rb");
        if (f) { size_t got = fread(sram, 1, g_sram_size, f); (void)got; fclose(f); }
        g_sram_shadow = malloc(g_sram_size);
        if (g_sram_shadow) memcpy(g_sram_shadow, sram, g_sram_size);
    }
    gfx_clear(0);
    printf("libretro: %s %s, %.2f fps, %.0f Hz audio\n", si.library_name, si.library_version, g_core_fps, g_core_rate);
    return NULL;
}

static void save_sram_if_changed(int force) {
    uint8_t *sram = g_dl ? C.get_memory_data(RETRO_MEMORY_SAVE_RAM) : NULL;
    if (!sram || !g_sram_shadow) return;
    if (!force && !memcmp(sram, g_sram_shadow, g_sram_size)) return;
    memcpy(g_sram_shadow, sram, g_sram_size);
    FILE *f = fopen(g_save_path, "wb");
    if (f) { fwrite(sram, 1, g_sram_size, f); fclose(f); }
}

const int16_t *lr_frame(void) {
    C.run();
    g_frame++;
    resample_frame();
    if (g_frame % 60 == 0) save_sram_if_changed(0);
    return g_out;
}

void lr_stop(void) {
    if (!g_dl) return;
    save_sram_if_changed(0);
    C.unload_game();
    C.deinit();
    dlclose(g_dl);
    g_dl = NULL;
    free(g_rom); g_rom = NULL;
    free(g_sram_shadow); g_sram_shadow = NULL;
    g_sram_size = 0;
}

const char *lr_core_name(void) { return g_core_name; }
