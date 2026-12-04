#!/usr/bin/env python3
"""pack_cart.py - build and inspect MadDeck .cart files (spec/cart_v1.h).

  pack:    pack_cart.py game.wasm -o game.cart --title "My Game" --author "me" [--assets blob.bin]
  inspect: pack_cart.py --info game.cart

Layout: [64-byte cart_header_t][code payload][asset blob]. The CRC32 (zlib)
covers every byte after the header. Only the Python standard library is used.
"""
import argparse
import struct
import sys
import zlib

HEADER_FMT = "<4sHH24s12sIIIII"
HEADER_SIZE = struct.calcsize(HEADER_FMT)
assert HEADER_SIZE == 64, HEADER_SIZE

MAGIC = b"CART"
API_VERSION = 1
FLAG_WASM = 1 << 0
REQUIRED_EXPORTS = ("cart_v1_init", "cart_v1_update")
ALLOWED_IMPORTS = {"clear", "pset", "rect_fill", "blit", "flip", "pad", "audio_enable",
                   "ticks_ms", "rand32", "save_read", "save_write"}


class CartError(Exception):
    pass


def _uleb(buf, pos):
    result = shift = 0
    while True:
        b = buf[pos]
        pos += 1
        result |= (b & 0x7F) << shift
        shift += 7
        if not b & 0x80:
            return result, pos


def _name(buf, pos):
    n, pos = _uleb(buf, pos)
    return buf[pos:pos + n].decode("utf-8", "replace"), pos + n


def check_wasm(data):
    """Validate the parts of a module the v1 ABI cares about. Returns a summary dict."""
    if data[:4] != b"\0asm" or data[4:8] != b"\1\0\0\0":
        raise CartError("not a WebAssembly v1 module")
    pos, imports, exports, memory = 8, [], [], None
    while pos < len(data):
        sid = data[pos]
        size, pos = _uleb(data, pos + 1)
        body, end = pos, pos + size
        if sid == 2:  # imports
            count, p = _uleb(data, body)
            for _ in range(count):
                mod, p = _name(data, p)
                fld, p = _name(data, p)
                kind = data[p]; p += 1
                if kind == 0:
                    _, p = _uleb(data, p)
                elif kind == 2:  # imported memory
                    raise CartError("cart must define its own memory, not import it")
                else:
                    raise CartError("only function imports are allowed (%s.%s)" % (mod, fld))
                imports.append((mod, fld))
        elif sid == 5:  # memory
            count, p = _uleb(data, body)
            if count != 1:
                raise CartError("exactly one memory required")
            flags, p = _uleb(data, p)
            initial, p = _uleb(data, p)
            maximum = None
            if flags & 1:
                maximum, p = _uleb(data, p)
            memory = (initial, maximum)
        elif sid == 7:  # exports
            count, p = _uleb(data, body)
            for _ in range(count):
                nm, p = _name(data, p)
                p += 1
                _, p = _uleb(data, p)
                exports.append(nm)
        pos = end
    for mod, fld in imports:
        if mod != "sys_v1" or fld not in ALLOWED_IMPORTS:
            raise CartError("import %s.%s is not part of sys_v1" % (mod, fld))
    for e in REQUIRED_EXPORTS:
        if e not in exports:
            raise CartError("missing export %s (link sdk/cart_rt.c)" % e)
    if memory is None:
        raise CartError("module has no memory section")
    if memory[0] != 1 or (memory[1] is not None and memory[1] != 1):
        raise CartError("memory must be exactly 1 page (64 KiB), got initial=%d max=%s" % memory)
    return {"imports": [f for _, f in imports], "exports": exports, "memory": memory}


def _fixed(s, n, what):
    b = s.encode("utf-8")
    if len(b) > n - 1:
        raise CartError("%s too long (max %d bytes)" % (what, n - 1))
    return b.ljust(n, b"\0")


def pack(code, title, author, assets=b""):
    check_wasm(code)
    code_off = HEADER_SIZE
    asset_off = code_off + len(code)
    body = code + assets
    hdr = struct.pack(HEADER_FMT, MAGIC, API_VERSION, FLAG_WASM,
                      _fixed(title, 24, "title"), _fixed(author, 12, "author"),
                      code_off, len(code), asset_off if assets else 0, len(assets),
                      zlib.crc32(body) & 0xFFFFFFFF)
    return hdr + body


def info(blob):
    if len(blob) < HEADER_SIZE:
        raise CartError("file too small")
    (magic, api, flags, title, author, code_off, code_size,
     asset_off, asset_size, crc) = struct.unpack_from(HEADER_FMT, blob)
    if magic != MAGIC:
        raise CartError("bad magic %r" % magic)
    actual = zlib.crc32(blob[HEADER_SIZE:]) & 0xFFFFFFFF
    out = {
        "title": title.split(b"\0")[0].decode(), "author": author.split(b"\0")[0].decode(),
        "api_version": api, "flags": flags, "code": (code_off, code_size),
        "assets": (asset_off, asset_size), "crc32": "%08x" % crc,
        "crc_ok": actual == crc,
    }
    if flags & FLAG_WASM:
        out["wasm"] = check_wasm(blob[code_off:code_off + code_size])
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("wasm", nargs="?", help="compiled cart code (.wasm)")
    ap.add_argument("-o", "--output", help="output .cart path")
    ap.add_argument("--title", help="game title (max 23 bytes)")
    ap.add_argument("--author", default="", help="author (max 11 bytes)")
    ap.add_argument("--assets", help="optional read-only asset blob")
    ap.add_argument("--info", metavar="CART", help="print and verify an existing .cart")
    a = ap.parse_args(argv)
    try:
        if a.info:
            with open(a.info, "rb") as f:
                for k, v in info(f.read()).items():
                    print("%-12s %s" % (k, v))
            return 0
        if not (a.wasm and a.output and a.title):
            ap.error("wasm, -o and --title are required when packing")
        with open(a.wasm, "rb") as f:
            code = f.read()
        assets = b""
        if a.assets:
            with open(a.assets, "rb") as f:
                assets = f.read()
        cart = pack(code, a.title, a.author, assets)
        with open(a.output, "wb") as f:
            f.write(cart)
        print("packed %s: %d bytes (code %d, assets %d)" % (a.output, len(cart), len(code), len(assets)))
        return 0
    except CartError as e:
        print("pack_cart: error: %s" % e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
