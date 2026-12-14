/* maddeck_crash.c - see maddeck_crash.h. */
#include "maddeck_crash.h"

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include "hardware/sync.h"

#define WATCHDOG_MS     5000          /* USB enumeration alone may block ~1 s */
#define ACT_SCRATCH     0             /* watchdog scratch 0-3 are the app's (SDK/boot ROM use 4-7) */
#define REC_MAGIC       0x4D444352u   /* "MDCR" */

/* Survives a watchdog reset: .uninitialized_data is not zeroed at boot. */
typedef struct {
    uint32_t magic;
    const char *what;   /* string literal in flash (read after reboot only) */
    uint32_t a, b;      /* e.g. faulting PC / LR, or panic arguments */
    uint32_t core, act, check;
} crash_rec_t;
static crash_rec_t __uninitialized_ram(crash_rec);

static uint32_t rec_check(const crash_rec_t *r) {
    return r->magic ^ (uint32_t)(uintptr_t)r->what ^ r->a ^ (r->b << 1) ^ (r->core << 2) ^ (r->act << 3) ^ 0xA5A5A5A5u;
}

void crash_activity(uint32_t act) { watchdog_hw->scratch[ACT_SCRATCH] = act; }

void __not_in_flash_func(crash_now)(const char *what, uint32_t a, uint32_t b) {
    (void)save_and_disable_interrupts();
    crash_rec.magic = REC_MAGIC;
    crash_rec.what = what;
    crash_rec.a = a;
    crash_rec.b = b;
    crash_rec.core = *(volatile uint32_t *)(SIO_BASE + SIO_CPUID_OFFSET);
    crash_rec.act = watchdog_hw->scratch[ACT_SCRATCH];
    crash_rec.check = rec_check(&crash_rec);
    /* reset straight away (no SDK calls: they may live in flash) */
    watchdog_hw->ctrl = WATCHDOG_CTRL_TRIGGER_BITS;
    for (;;) __asm volatile("nop");
}

/* SDK panic() -> here (linker --wrap=panic), so a panic in TinyUSB, PicoDVI
 * or the SDK shows on screen instead of halting a core. */
void __attribute__((noreturn)) __not_in_flash_func(__wrap_panic)(const char *fmt, ...) {
    uintptr_t lr;
    __asm volatile("mov %0, lr" : "=r"(lr));
    crash_now(fmt, (uint32_t)lr, 0xFFFFFFFFu);
}

/* Hard fault on either core: record the faulting PC and LR. */
void __not_in_flash_func(maddeck_hardfault_c)(const uint32_t *frame) {
    crash_now("HARD FAULT", frame[6], frame[5]);
}

void __attribute__((naked)) __not_in_flash_func(isr_hardfault)(void) {
    __asm volatile(
        "movs r0, #4        \n"
        "mov  r1, lr        \n"
        "tst  r0, r1        \n"
        "beq  1f            \n"
        "mrs  r0, psp       \n"
        "b    2f            \n"
        "1: mrs r0, msp     \n"
        "2: ldr r2, =maddeck_hardfault_c \n"
        "bx   r2            \n");
}

static const char *act_name(uint32_t act) {
    switch (act) {
    case ACT_BOOT:      return "STARTING UP";
    case ACT_MENU:      return "IN THE MENU";
    case ACT_VSYNC:     return "WAITING FOR VIDEO";
    case ACT_USB:       return "TALKING TO A USB DEVICE";
    case ACT_SD_MOUNT:  return "MOUNTING THE SD CARD";
    case ACT_SD_SCAN:   return "READING THE SD CARD";
    case ACT_ROM_READ:  return "READING THE GAME";
    case ACT_ROM_FLASH: return "COPYING THE GAME TO FLASH";
    case ACT_GAME:      return "RUNNING THE GAME";
    case ACT_AUDIO:     return "MAKING SOUND";
    default:            return "STARTING UP";
    }
}

static void upcase(char *s) {
    for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32);
}

static bool have_rec, have_hang;
static crash_rec_t rec;
static uint32_t hang_act;

void crash_init(void) {
    have_rec = crash_rec.magic == REC_MAGIC && crash_rec.check == rec_check(&crash_rec);
    if (have_rec) rec = crash_rec;
    /* a watchdog *timeout* (not a forced reset or power-on) = core 0 hung */
    have_hang = !have_rec && (watchdog_hw->reason & WATCHDOG_REASON_TIMER_BITS) &&
                watchdog_hw->scratch[ACT_SCRATCH] >= ACT_BOOT && watchdog_hw->scratch[ACT_SCRATCH] <= ACT_AUDIO;
    hang_act = watchdog_hw->scratch[ACT_SCRATCH];
    memset(&crash_rec, 0, sizeof crash_rec);
    crash_activity(ACT_BOOT);
    watchdog_enable(WATCHDOG_MS, true);
}

bool crash_last(char *l1, char *l2, uint32_t size) {
    l1[0] = l2[0] = 0;
    if (have_rec) {
        if (rec.b == 0xFFFFFFFFu) {         /* panic: show its (unformatted) message */
            snprintf(l1, size, "ERROR: %s", rec.what);
            l1[strcspn(l1, "\r\n%")] = 0;
            snprintf(l2, size, "CORE %u, %s (AT %08X)", (unsigned)rec.core, act_name(rec.act), (unsigned)rec.a);
        } else {
            snprintf(l1, size, "%s ON CORE %u, %s", rec.what, (unsigned)rec.core, act_name(rec.act));
            snprintf(l2, size, "PC %08X LR %08X", (unsigned)rec.a, (unsigned)rec.b);
        }
    } else if (have_hang) {
        snprintf(l1, size, "STOPPED RESPONDING WHILE");
        snprintf(l2, size, "%s", act_name(hang_act));
    } else {
        return false;
    }
    upcase(l1);
    upcase(l2);
    printf("previous run failed: %s / %s\n", l1, l2);
    return true;
}
