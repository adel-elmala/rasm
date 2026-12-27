"""Run rasm_viewer_http_tests against a web server on this computer, which also misbehaves as real ones do.

    python tests/viewer/http_test.py <path to rasm_viewer_http_tests>
"""

import http.server
import os
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib

SIZE = 300000
FILE = bytes((i ^ i >> 8 ^ i >> 16) & 255 for i in range(SIZE))  # makeByte in httpFileTests.cpp
START = 64 << 10  # the part a viewer asks for first

requests = {}  # by path
lock = threading.Lock()


def make_png(side):
    """The first and last part of a PNG, with nothing in between."""
    parts = [(b"IHDR", struct.pack(">IIBBBBB", side, side, 8, 2, 0, 0, 0)), (b"IEND", b"")]
    return b"\x89PNG\r\n\x1a\n" + b"".join(struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data)) for kind, data in parts)


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def fail(self, status):
        self.send_response(status)
        self.send_header("Content-Length", "5")
        self.end_headers()
        self.wfile.write(b"error")

    def send_map_image(self, kind, tile, count):
        if kind.isdigit() or (count > 1 and kind in ("busy-later", "gone-later")):
            return self.fail({"busy-later": 503, "gone-later": 404}.get(kind) or int(kind))
        if kind == "circle-later" and count > 1:
            self.send_response(302)
            self.send_header("Location", self.path)
            self.send_header("Content-Length", "0")
            return self.end_headers()
        if kind == "pause" and tile == "3/0/0":
            self.send_response(429)
            self.send_header("Retry-After", "40")
            self.send_header("Content-Length", "0")
            return self.end_headers()
        if kind == "slow":
            time.sleep(5)
        bodies = {"page": b"<html>Please log in</html>", "cut": make_png(256)[:-8], "wide": make_png(8192), "heavy": make_png(256) + bytes(9 << 20)}
        body = bodies.get(kind) or make_png(256) + f"{tile} #{count}".encode()
        self.send_response(200)
        self.send_header("Cache-Control", "max-age=86400" if kind in ("day", "cut", "wide", "heavy") else "max-age=0")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except OSError:
            self.close_connection = True

    def do_GET(self):
        with lock:
            requests[self.path] = count = requests.get(self.path, 0) + 1
        path = self.path.split("?")[0]
        image = re.fullmatch(r"/map-([^/]+)/(\d+/\d+/\d+)\.png", path)
        if image:
            return self.send_map_image(image[1], image[2], count)
        if path in ("/404", "/403"):
            return self.fail(int(path[1:]))
        if path == "/busy" and count < 3:
            return self.fail(503)
        if path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "/file")
            self.send_header("Content-Length", "0")
            return self.end_headers()
        if path == "/to-disk":
            self.send_response(302)
            self.send_header("Location", "file:///etc/hosts")
            self.send_header("Content-Length", "0")
            return self.end_headers()
        if path == "/whole":  # knows no ranges
            self.send_response(200)
            self.send_header("Content-Length", str(1 << 40))
            self.end_headers()
            try:
                while True:
                    self.wfile.write(FILE)
            except OSError:
                self.close_connection = True
                return None

        first, last = map(int, re.fullmatch(r"bytes=(\d+)-(\d+)", self.headers["Range"]).groups())
        last = min(last, SIZE - 1)
        if path == "/other-part" and first > 0:
            first, last = first - 1, last - 1
        if path == "/short":  # less than it was asked for, as some caches answer
            last = min(last, first + 9999)
        body = FILE[first:last + 1]
        # The connection is lost: halfway once, or always, past the start.
        lost = first >= START and (path == "/down" or (path in ("/drops", "/drops-once") and count < 4))
        size = SIZE + 1 if path == "/changed" and count > 1 else SIZE
        self.send_response(206)
        self.send_header("Content-Range", f"bytes {first}-{last}/{size}")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body[:len(body) // 2] if lost else body)
        self.close_connection = lost


def main():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    address = f"http://127.0.0.1:{server.server_port}"
    # A proxy of the machine's would not know this address.
    environment = dict(os.environ, RASM_TEST_SERVER=address, NO_PROXY="127.0.0.1", no_proxy="127.0.0.1")
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        environment.update(HOME=folder, XDG_CACHE_HOME=folder, LOCALAPPDATA=folder)
        code = subprocess.run([sys.argv[1]], env=environment, timeout=120).returncode
    sys.exit(code)


if __name__ == "__main__":
    main()
