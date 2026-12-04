#!/usr/bin/env python3
"""Write small PNG files as seeds for the PNG fuzz target (core/fuzz/png_fuzz.cpp).

Usage: python3 scripts/png-seeds.py <dir>
Made with Python's zlib, so the seeds do not come from our own writer:
RGBA 8-bit, gray 2-bit, palette 4-bit with tRNS, RGB 16-bit, each with
another row filter.
"""
import struct
import sys
import zlib
from pathlib import Path


def chunk(kind: bytes, body: bytes) -> bytes:
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def png(w: int, h: int, color_type: int, depth: int, rows: bytes, extra: bytes = b"") -> bytes:
    ihdr = struct.pack(">IIBBBBB", w, h, depth, color_type, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + extra
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def main() -> None:
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    w, h = 12, 9
    rgba = b"".join(b"\x00" + bytes((x * 20 + y * 3 + c * 50) % 256 for x in range(w) for c in range(4))
                    for y in range(h))
    (out / "rgba8.png").write_bytes(png(w, h, 6, 8, rgba))
    gray = b"".join(b"\x01" + bytes([0x1B, 0xE4, 0x6C]) for _ in range(h))
    (out / "gray2.png").write_bytes(png(w, h, 0, 2, gray))
    pal = b"".join(b"\x02" + bytes([0x01, 0x23, 0x45, 0x67, 0x10, 0x32]) for _ in range(h))
    extra = chunk(b"PLTE", bytes(range(48))) + chunk(b"tRNS", bytes([0, 128, 255]))
    (out / "palette4.png").write_bytes(png(w, h, 3, 4, pal, extra))
    rgb16 = b"".join(b"\x04" + bytes((x * 7 + y) % 256 for x in range(6 * 5)) for y in range(4))
    (out / "rgb16.png").write_bytes(png(5, 4, 2, 16, rgb16))


if __name__ == "__main__":
    main()
