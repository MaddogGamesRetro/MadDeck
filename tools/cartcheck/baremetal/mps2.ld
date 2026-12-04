/* Memory map of QEMU's mps2-an385 board: code SRAM at 0, data SRAM at 0x20000000.
 * QEMU loads every ELF segment in place, so .data needs no copy at start-up. */
MEMORY {
    CODE (rx)  : ORIGIN = 0x00000000, LENGTH = 4M
    RAM  (rwx) : ORIGIN = 0x20000000, LENGTH = 4M
}
ENTRY(maddeck_reset_handler)
STACK_SIZE = 512K;

SECTIONS {
    .text : {
        KEEP(*(.vectors))
        *(.text*) *(.rodata*)
        KEEP(*(.init)) KEEP(*(.fini))
        . = ALIGN(4);
        __preinit_array_start = .; KEEP(*(.preinit_array)) __preinit_array_end = .;
        __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .;
        __fini_array_start = .; KEEP(*(.fini_array)) __fini_array_end = .;
        *(.eh_frame*)
    } > CODE
    .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) } > CODE

    .data : { *(.data*) . = ALIGN(4); } > RAM
    .bss (NOLOAD) : {
        __bss_start__ = .; *(.bss*) *(COMMON) . = ALIGN(8); __bss_end__ = .;
    } > RAM
    .stack (NOLOAD) : {
        __StackLimit = .; . += STACK_SIZE; . = ALIGN(8); __StackTop = .;
    } > RAM
    end = .; __end__ = .;
    PROVIDE(__stack = __StackTop);
    /* heap: from `end` up to the end of RAM (newlib _sbrk) */
    __HeapLimit = ORIGIN(RAM) + LENGTH(RAM);
}
