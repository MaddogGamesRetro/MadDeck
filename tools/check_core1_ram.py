#!/usr/bin/env python3
"""check_core1_ram.py OBJDUMP ELF: fail the firmware build if core 1 (DVI
video) or the crash handlers can reach code in XIP flash.

Core 1 must never wait for flash: a cache miss while core 0 hammers XIP can
make it miss a scanline deadline, and core 0 erases/programs flash while core 1
keeps running (firmware/storage.c), when any flash access would fault.

Walks direct calls (bl/b) from the roots below. Literal-pool references to
flash are allowed only when they point at a text string (panic messages are
stored as pointers and never read on core 1)."""
import re
import subprocess
import sys
from collections import defaultdict

ROOTS = [
    # core 1: thread, DMA IRQ, and the scanline callback PicoDVI calls via pointer
    "dvi_scanbuf_main_8bpp", "dvi_dma0_irq", "dvi_dma_irq_handler", "scanline_callback",
    # crash path (either core, possibly while flash is busy)
    "crash_now", "__wrap_panic", "HardFault_Handler", "maddeck_hardfault_c",
]
FLASH_LO, FLASH_HI = 0x10000000, 0x20000000

objdump, elf = sys.argv[1], sys.argv[2]
dis = subprocess.check_output([objdump, "-d", elf], text=True).splitlines()

addr, calls, lits = {}, defaultdict(set), defaultdict(set)
cur = None
for line in dis:
    m = re.match(r"^([0-9a-f]{8}) <([^>]+)>:", line)
    if m:
        cur = m.group(2)
        addr[cur] = int(m.group(1), 16)
        continue
    if not cur:
        continue
    m = re.search(r"\s(?:bl|blx|b|b\w\w)(?:\.n|\.w)?\s+[0-9a-f]+ <([^+>]+)", line)
    if m:
        calls[cur].add(m.group(1))
    m = re.search(r"\.word\s+0x(1[0-9a-f]{7})\b", line)
    if m:
        lits[cur].add(int(m.group(1), 16))


def is_string(a):
    out = subprocess.check_output(
        [objdump, "-s", "--start-address=%#x" % a, "--stop-address=%#x" % (a + 96), elf], text=True)
    data = b""
    for line in out.splitlines():
        m = re.match(r"^ [0-9a-f]{8} ((?:[0-9a-f]{2,8} ?)+)", line)
        if m:
            data += bytes.fromhex(m.group(1).replace(" ", ""))
    if b"\0" not in data:
        return False
    s = data[:data.index(b"\0")]
    return len(s) >= 1 and all(32 <= c < 127 or c in (9, 10, 13) for c in s)


missing = [r for r in ROOTS if r not in addr]
if missing:
    sys.exit("check_core1_ram: roots not found in the ELF: %s" % ", ".join(missing))

parent, stack = {}, [(r, None) for r in ROOTS]
while stack:
    f, p = stack.pop()
    if f in parent:
        continue
    parent[f] = p
    for c in calls.get(f, ()):
        stack.append((c, f))


def chain(f):
    out = [f]
    while parent.get(out[-1]):
        out.append(parent[out[-1]])
    return " <- ".join(out)


bad = []
for f in parent:
    a = addr.get(f)
    if a is not None and FLASH_LO <= a < FLASH_HI:
        bad.append("code in flash: " + chain(f))
    for lit in sorted(lits.get(f, ())):
        if not is_string(lit):
            bad.append("flash data %#x read by: %s" % (lit, chain(f)))

if bad:
    print("check_core1_ram: core 1 / crash path reaches XIP flash:")
    for b in bad:
        print("  " + b)
    sys.exit("check_core1_ram FAILED: mark these __not_in_flash_func or keep them off core 1")
print("core 1: %d functions reachable, all in RAM" % len(parent))
