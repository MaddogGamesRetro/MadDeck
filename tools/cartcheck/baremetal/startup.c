/* Bare-metal Cortex-M startup for cartcheck under QEMU (machine mps2-an385).
 *
 * The code is compiled for the RP2040's Cortex-M0+ (ARMv6-M, no FPU, same
 * newlib/libgcc soft-float as the firmware) and runs on QEMU's Cortex-M3,
 * which executes every ARMv6-M instruction. Two settings make the M3 behave
 * like the M0+ where it matters:
 *   - CCR.UNALIGN_TRP: unaligned LDR/STR fault, as they always do on the M0+
 *   - a fault handler that reports and exits instead of hanging
 * stdio and file access go to the host through ARM semihosting (rdimon). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

extern uint32_t __StackTop, __StackLimit;
extern void _start(void);           /* newlib rdimon crt0: zeroes .bss, gets argv, calls main */

#define SCB_CCR (*(volatile uint32_t *)0xE000ED14u)
#define SCB_CFSR (*(volatile uint32_t *)0xE000ED28u)
#define CCR_UNALIGN_TRP (1u << 3)

static void fault_handler(void) {
    printf("FAULT: CFSR=%08x (unaligned access or bad memory) - this would crash an RP2040\n",
           (unsigned)SCB_CFSR);
    exit(3);
}

void maddeck_reset_handler(void);
void maddeck_reset_handler(void) {
    SCB_CCR |= CCR_UNALIGN_TRP;
    _start();
    for (;;) {}
}

/* newlib's crt0 may move the stack (semihosting HEAP_INFO), so the stack is
 * painted from main() downwards and measured relative to that point. */
#define PAINT_BYTES (256 * 1024)
static uint32_t *g_paint_top, *g_paint_bottom;

__attribute__((section(".vectors"), used))
static void (*const vectors[16])(void) = {
    (void (*)(void))&__StackTop, maddeck_reset_handler,
    fault_handler, fault_handler, fault_handler, fault_handler, fault_handler,
};

__attribute__((noinline)) void baremetal_stack_reset(void) {
    for (uint32_t *p = g_paint_bottom; p < g_paint_top; p++) *p = 0xC0DEC0DEu;
}

__attribute__((noinline)) void baremetal_init(void) {
    uint32_t *sp;
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    g_paint_top = sp - 16;                              /* leave our own frame alone */
    g_paint_bottom = g_paint_top - PAINT_BYTES / 4;
    baremetal_stack_reset();
}

#include <malloc.h>
uint32_t baremetal_heap_bytes(void) { return (uint32_t)mallinfo().arena; }   /* sbrk high-water */
uint32_t baremetal_heap_in_use(void) { return (uint32_t)mallinfo().uordblks; }

/* bytes of native stack used below main() - what the RP2040 must provide */
uint32_t baremetal_stack_used(void) {
    uint32_t *p = g_paint_bottom;
    while (p < g_paint_top && *p == 0xC0DEC0DEu) p++;
    return (uint32_t)((uint8_t *)g_paint_top - (uint8_t *)p);
}

const char *baremetal_platform(void) { return "cortex-m0plus-baremetal"; }
