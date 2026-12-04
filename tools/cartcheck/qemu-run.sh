#!/bin/sh
# qemu-run.sh PROGRAM.elf [ARGS...] - run a bare-metal cartcheck build on
# QEMU's Cortex-M board; ARGS reach main() through ARM semihosting.
# Set MADDECK_QEMU to use a qemu-system-arm that is not on PATH.
set -eu
QEMU=${MADDECK_QEMU:-qemu-system-arm}
ELF=$1; shift
SH="enable=on,target=native,arg=$(basename "$ELF")"
for a in "$@"; do
    SH="$SH,arg=$(printf '%s' "$a" | sed 's/,/,,/g')"   # QEMU escapes ',' as ',,'
done
exec timeout 600 "$QEMU" -M mps2-an385 -nographic -monitor none -serial none \
     -semihosting-config "$SH" -kernel "$ELF"
