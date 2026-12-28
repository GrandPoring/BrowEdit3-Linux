#!/usr/bin/env python3
"""Write the small fixture files the tests use. Run it again only to change them.

    python3 tests/data/make_fixtures.py

tiny.grf: a version 0x200 GRF with two files:
    data\\hello.txt          "hello grf"            (zlib-compressed)
    data\\texture\\a.bmp     a 2x2, 24-bit BMP      (zlib-compressed)
"""
import struct
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent


def bmp_2x2():
    """A 2x2 24-bit BMP: red, green / blue, white (rows are stored bottom-up)."""
    rows = [bytes([255, 0, 0, 255, 255, 255]) + b'\0\0',   # bottom row: blue, white (BGR)
            bytes([0, 0, 255, 0, 255, 0]) + b'\0\0']       # top row: red, green (BGR)
    pixels = b''.join(rows)
    header = struct.pack('<2sIHHI', b'BM', 14 + 40 + len(pixels), 0, 0, 14 + 40)
    info = struct.pack('<IiiHHIIiiII', 40, 2, 2, 1, 24, 0, len(pixels), 2835, 2835, 0, 0)
    return header + info + pixels


def write_grf(path, files):
    """A version 0x200 GRF: each file zlib-compressed, then the compressed file table."""
    body, table = b'', b''
    for name, data in files:
        z = zlib.compress(data, 9)
        padded = z + b'\0' * (-len(z) % 8)
        table += name + b'\0' + struct.pack('<IIIBI', len(z), len(padded), len(data), 1, len(body))
        body += padded
    t = zlib.compress(table, 9)
    head = b'Master of Magic\0' + bytes(range(1, 15))
    with open(path, 'wb') as f:
        f.write(head + struct.pack('<IIII', len(body), 0, len(files) + 7, 0x200) + body
                + struct.pack('<II', len(t), len(table)) + t)


if __name__ == '__main__':
    write_grf(HERE / 'tiny.grf', [(b'data\\hello.txt', b'hello grf'),
                                  (b'data\\texture\\a.bmp', bmp_2x2())])
    print('wrote', HERE / 'tiny.grf')
