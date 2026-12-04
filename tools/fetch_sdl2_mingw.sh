#!/bin/sh
# fetch_sdl2_mingw.sh - download the official SDL2 development package for
# mingw-w64 (zlib licence) into third_party/SDL2-mingw, for the Windows build
# (cmake/toolchain-mingw-w64.cmake). Pinned version, checked by SHA-256.
set -eu
VER=2.32.10
SHA256=83a5d74012311edc3c0d40ea6faecbe57ad692aa033fa5dc273cc937e3938ff2
cd "$(dirname "$0")/.."
DEST=third_party/SDL2-mingw
[ -f "$DEST/x86_64-w64-mingw32/bin/SDL2.dll" ] && { echo "SDL2 $VER already in $DEST"; exit 0; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
curl -fsSL -o "$TMP/sdl.tgz" \
    "https://github.com/libsdl-org/SDL/releases/download/release-$VER/SDL2-devel-$VER-mingw.tar.gz"
echo "$SHA256  $TMP/sdl.tgz" | sha256sum -c -
mkdir -p "$DEST"
tar -xzf "$TMP/sdl.tgz" -C "$TMP"
cp -r "$TMP/SDL2-$VER/x86_64-w64-mingw32" "$DEST/"
cp "$TMP/SDL2-$VER/LICENSE.txt" "$DEST/" 2>/dev/null || true
echo "SDL2 $VER -> $DEST"
