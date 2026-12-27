#!/usr/bin/env python3
"""A map service for tests, with made-up images: no test loads a real service's.

    python tools/map_server.py 8130      # then: rasm_viewer <scan> --map http://localhost:8130/tiles/{z}/{x}/{y}.png
                                         #       --terrain http://localhost:8130/heights/{z}/{x}/{y}.png

Each tile has a color, a checkered pattern and a dark edge, so a tile at a wrong place, turned or at another level shows.
The heights are round hills, 20 metres high and about 600 metres apart, the same ones on every level that can show them.
tools/web_test.py serves the same images to the viewer's page.
"""

import http.server
import math
import re
import struct
import sys
import zlib

SIZE = 256
COLORS = [(230, 120, 90), (90, 170, 230), (120, 200, 120), (230, 200, 90)]


def make_tile(level, x, y):
    """The tile's PNG: a white bar near its top, 8 pixels long for each level."""
    color = COLORS[x % 2 + 2 * (y % 2)]
    pair = [bytes(color) * 32 + bytes(value - 40 for value in color) * 32, bytes(value - 40 for value in color) * 32 + bytes(color) * 32]
    rows = []
    for j in range(SIZE):
        row = bytearray(pair[j // 32 % 2] * (SIZE // 64))
        if 40 <= j < 56:
            row[24:24 + 24 * level] = b"\xff" * (24 * level)
        row[:6] = row[-6:] = bytes(6)
        rows.append(b"\0" + bytes(SIZE * 3 if j < 2 or j >= SIZE - 2 else row))
    return pack_png(rows)


def make_heights(level, x, y):
    """The tile's heights as a Terrarium PNG: metres = 256 R + G + B / 256 - 32768."""
    waves = 2 * math.pi * 65536 / (SIZE << level)  # a hill is 1/65536 of the map wide
    east = [math.sin(waves * (x * SIZE + i + 0.5)) for i in range(SIZE)]
    south = [math.sin(waves * (y * SIZE + j + 0.5)) for j in range(SIZE)]
    fades = level >= 8  # coarser samples would miss most hills
    rows = []
    for j in range(SIZE):
        row = bytearray(b"\0")
        for i in range(SIZE):
            row += int((32768 + 130 + (10 * east[i] * south[j] if fades else 0)) * 256).to_bytes(3, "big")
        rows.append(bytes(row))
    return pack_png(rows)


def pack_png(rows):
    parts = [(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0)), (b"IDAT", zlib.compress(b"".join(rows))), (b"IEND", b"")]
    return b"\x89PNG\r\n\x1a\n" + b"".join(struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data)) for kind, data in parts)


def get_tile(path):
    """The image a request's path asks for, or None."""
    tile = re.fullmatch(r"/(tiles|heights)/(\d{1,2})/(\d+)/(\d+)\.png", path)
    if not tile or (tile[1] == "heights" and int(tile[2]) > 15):
        return None
    return (make_tile if tile[1] == "tiles" else make_heights)(int(tile[2]), int(tile[3]), int(tile[4]))


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *_):
        pass

    def do_GET(self):
        image = get_tile(self.path)
        self.send_response(404 if image is None else 200)
        self.send_header("Content-Type", "image/png")
        self.send_header("Content-Length", str(len(image or b"")))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(image or b"")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler).serve_forever()
