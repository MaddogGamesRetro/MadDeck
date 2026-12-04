#!/usr/bin/env python3
"""Self-test for pack_cart.py using a hand-assembled minimal Wasm module."""
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pack_cart as pc  # noqa: E402


def leb(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        out.append(b | (0x80 if n else 0))
        if not n:
            return bytes(out)


def name(s):
    return leb(len(s)) + s.encode()


def section(sid, body):
    return bytes([sid]) + leb(len(body)) + body


def module(pages=1, extra_import=None):
    types = section(1, leb(1) + b"\x60\x00\x00")                       # () -> ()
    imps = [("sys_v1", "flip")] + ([extra_import] if extra_import else [])
    imports = section(2, leb(len(imps)) + b"".join(name(m) + name(f) + b"\x00" + leb(0) for m, f in imps))
    funcs = section(3, leb(2) + leb(0) + leb(0))
    memory = section(5, leb(1) + b"\x01" + leb(pages) + leb(pages))
    n = len(imps)
    exports = section(7, leb(3) + name("memory") + b"\x02" + leb(0)
                      + name("cart_v1_init") + b"\x00" + leb(n)
                      + name("cart_v1_update") + b"\x00" + leb(n + 1))
    body = leb(0) + b"\x0b"
    code = section(10, leb(2) + (leb(len(body)) + body) * 2)
    return b"\0asm\1\0\0\0" + types + imports + funcs + memory + exports + code


def expect_error(fn, *a):
    try:
        fn(*a)
    except pc.CartError:
        return
    raise AssertionError("expected CartError from %s%r" % (fn.__name__, a))


def main():
    wasm = module()
    cart = pc.pack(wasm, "Test Game", "tester", b"ASSETS")
    assert len(cart) == 64 + len(wasm) + 6
    hdr = struct.unpack_from(pc.HEADER_FMT, cart)
    assert hdr[0] == b"CART" and hdr[1] == 1 and hdr[2] == 1
    assert hdr[5] == 64 and hdr[6] == len(wasm)
    assert hdr[7] == 64 + len(wasm) and hdr[8] == 6
    assert hdr[9] == zlib.crc32(cart[64:]) & 0xFFFFFFFF
    i = pc.info(cart)
    assert i["crc_ok"] and i["title"] == "Test Game" and i["author"] == "tester"

    corrupt = bytearray(cart); corrupt[-1] ^= 0xFF
    assert not pc.info(bytes(corrupt))["crc_ok"]

    expect_error(pc.pack, module(pages=2), "x", "y")
    expect_error(pc.pack, module(extra_import=("env", "printf")), "x", "y")
    expect_error(pc.pack, b"not wasm", "x", "y")
    expect_error(pc.pack, wasm, "a" * 24, "y")
    expect_error(pc.pack, wasm, "x", "b" * 12)
    print("pack_cart self-test: OK")


if __name__ == "__main__":
    main()
