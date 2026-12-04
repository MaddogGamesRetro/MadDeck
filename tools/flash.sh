#!/bin/sh
# flash.sh - build the firmware and copy it to a MadDeck board in BOOTSEL mode.
# Usage: tools/flash.sh            (hold BOOT while plugging the board in)
# No sudo needed: the RPI-RP2 drive is mounted with udisksctl if necessary.
set -eu
cd "$(dirname "$0")/.."
UF2=build-fw/maddeck.uf2

[ -f build-fw/build.ninja ] || cmake -S firmware -B build-fw -G Ninja
cmake --build build-fw

echo "Waiting for the board: hold BOOT and plug in USB (Ctrl-C to cancel)..."
DEV=""
while [ -z "$DEV" ]; do
    DEV=$(lsblk -rpno NAME,LABEL | awk '$2=="RPI-RP2"{print $1; exit}')
    [ -n "$DEV" ] || sleep 1
done

MNT=$(lsblk -rno MOUNTPOINT "$DEV" | head -n1)
if [ -z "$MNT" ]; then
    udisksctl mount -b "$DEV" >/dev/null
    MNT=$(lsblk -rno MOUNTPOINT "$DEV" | head -n1)
fi
[ -n "$MNT" ] || { echo "could not mount $DEV" >&2; exit 1; }

echo "Flashing $UF2 -> $MNT"
cp "$UF2" "$MNT/"
sync
echo "Done. The board reboots into MadDeck by itself."
