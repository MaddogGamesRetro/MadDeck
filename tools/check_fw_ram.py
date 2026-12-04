#!/usr/bin/env python3
"""check_fw_ram.py NM ELF CART_HEAP RESERVE: fail the firmware build if the
heap left after static RAM can't hold the cart budget plus the firmware's
own reserve (a change that grows static RAM must not silently break carts
that cartcheck says fit)."""
import subprocess
import sys

nm, elf, cart_heap, reserve = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
syms = {}
for line in subprocess.check_output([nm, elf], text=True).splitlines():
    p = line.split()
    if len(p) == 3:
        syms[p[2]] = int(p[0], 16)
heap = syms["__StackLimit"] - syms["__bss_end__"]
need = cart_heap + reserve
print(f"RAM: {heap} bytes of heap for carts (budget {cart_heap} + firmware reserve {reserve})")
if heap < need:
    sys.exit(f"RAM CHECK FAILED: heap {heap} < {need}; static RAM grew - carts that pass cartcheck would not fit")
