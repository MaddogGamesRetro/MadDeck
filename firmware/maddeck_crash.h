/* maddeck_crash.h - make every failure visible: panics, hard faults and hangs are
 * recorded in RAM that survives a watchdog reset, the board restarts, and the
 * next boot shows what happened on screen (and on the UART) instead of
 * freezing silently. */
#ifndef MADDECK_CRASH_H
#define MADDECK_CRASH_H
#include <stdbool.h>
#include <stdint.h>

/* What core 0 is doing right now; a hang reports the last one set. */
enum {
    ACT_BOOT = 1, ACT_MENU, ACT_VSYNC, ACT_USB, ACT_SD_MOUNT, ACT_SD_SCAN,
    ACT_ROM_READ, ACT_ROM_FLASH, ACT_GAME, ACT_AUDIO,
};

/* Watchdog on for good (all modes): a hang anywhere restarts the board. */
void crash_init(void);
void crash_activity(uint32_t act);
/* Stop now and restart, recording why (callable from either core, from
 * IRQs and while flash is being written: runs from RAM, formats nothing). */
void __attribute__((noreturn)) crash_now(const char *what, uint32_t a, uint32_t b);

/* After a restart caused by a failure: two short lines for the screen
 * (empty strings if the last restart was a normal power-on). */
bool crash_last(char *line1, char *line2, uint32_t size);

#endif
