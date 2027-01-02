#!/usr/bin/env python3
"""Run an example's web page in headless Chrome and compare its frame with the native program's.

    python tools/web_test.py                                          # 21_renderer, on the Mac's or PC's GPU
    python tools/web_test.py --example 40_web_model                   # the page that fetches a model
    python tools/web_test.py --example 43_guide_labs --scene lights   # a scene that runs inside a guide
    python tools/web_test.py --example rasm_viewer --scan <file.copc.laz>  # the viewer opens the scan from this server
    python tools/web_test.py --example rasm_viewer --scan <file.las> --pick   # or as a file the user picked
    python tools/web_test.py --lavapipe --pack <file> --reference <png>   # CI: Chrome on lavapipe (Linux)

The page comes from the web preset (build/web/examples), its shaders from a WGSL shader pack, and the reference is frame
--frames of the native example (--headless --wait-for-loads --no-lods --frames N --out <png>), made here when --reference
names none. This script serves the page and the repo's assets/, and adds the run's arguments to the page; the program
then renders its frames and exits as a headless native run does, and the page sends back frame N, what its canvas showed
then, and the console's text. The test fails when the program does not exit with 0, when anything warns or fails in the
console, when WebGPU reports an error, or when more than --max-pixels percent of the pixels of the frame or of the canvas
differ by more than --threshold in a channel. Both programs draw whole meshes (--no-lods): a page rounds differently when
it simplifies one. A page and the desktop viewer have other amounts of memory for each sorting thread,
which gives a scan another sample of its points and another picture when it is large (D97): --scan with --pick needs a
small scan, and for a million points a --reference from a machine with at most 10 processor threads.

Chrome runs with a profile of its own, in a temporary folder.
"""

import argparse
import http.server
import json
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.parse
import zlib

import map_server

ROOT = pathlib.Path(__file__).resolve().parent.parent
CHROME = ["/Applications/Google Chrome.app/Contents/MacOS/Google Chrome", "google-chrome", "google-chrome-stable", "chromium",
          r"C:\Program Files\Google\Chrome\Application\chrome.exe"]

# The top left of the viewer's picture, which is not compared: its panel has other words, and one line more, in a page.
PANEL = (330, 420)
OPEN_PANEL = (330, 800)  # with the results of --measure, --link or --count

# Before the page's script: WebGPU's errors, and the console's text.
HEAD = """<script>
const report = {console: [], errors: []};
for (const kind of ["log", "warn", "error"]) {
    const write = console[kind];
    console[kind] = (...text) => { report.console.push([kind, text.join(" ")]); write.apply(console, text); };
}
const send = (path, body) => fetch(path, {method: "POST", body});
const finish = () => send("/report", JSON.stringify(report));
// For a page that never finishes: what it said so far.
setInterval(() => {
    report.status = document.getElementById("status")?.textContent;
    send("/progress", JSON.stringify(report));
}, 1000);
// The canvas holds a frame only until the task that drew it ends, so each frame is copied in a microtask of that task.
// WebGPU copies it: Chrome on lavapipe cannot (toBlob gives a black picture there).
let shown = null;
if (globalThis.GPUCanvasContext) {
    const canvasClass = GPUCanvasContext.prototype;
    const {configure, getCurrentTexture} = canvasClass;
    let device = null;
    GPUDevice.prototype.destroy = () => {}; // the copy is read after the program ended
    canvasClass.configure = function (setup) {
        device = setup.device;
        shown = null;
        return configure.call(this, {...setup, usage: (setup.usage ?? GPUTextureUsage.RENDER_ATTACHMENT) | GPUTextureUsage.COPY_SRC});
    };
    canvasClass.getCurrentTexture = function () {
        const texture = getCurrentTexture.call(this);
        queueMicrotask(() => {
            const {width, height, format} = texture;
            const bytesPerRow = Math.ceil(width * 4 / 256) * 256;
            shown ??= {width, height, format, bytesPerRow, buffer: device.createBuffer({size: bytesPerRow * height, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ})};
            const encoder = device.createCommandEncoder();
            encoder.copyTextureToBuffer({texture}, {buffer: shown.buffer, bytesPerRow}, [width, height]);
            device.queue.submit([encoder.finish()]);
        });
        return texture;
    };
}
const getShown = async () => {
    const {width, height, format, bytesPerRow, buffer} = shown;
    await buffer.mapAsync(GPUMapMode.READ);
    const bytes = new Uint8Array(buffer.getMappedRange());
    const image = new ImageData(width, height);
    const [red, blue] = format.startsWith("bgra") ? [2, 0] : [0, 2];
    for (let y = 0, to = 0; y < height; ++y) {
        for (let from = y * bytesPerRow, end = from + width * 4; from < end; from += 4, to += 4)
            image.data.set([bytes[from + red], bytes[from + 1], bytes[from + blue], 255], to);
    }
    const canvas = new OffscreenCanvas(width, height);
    canvas.getContext("2d", {willReadFrequently: true}).putImageData(image, 0, 0);
    return canvas.convertToBlob();
};
addEventListener("error", (event) => { report.errors.push(event.message); finish(); });
addEventListener("unhandledrejection", (event) => { report.errors.push(String(event.reason?.stack ?? event.reason)); finish(); });
if (navigator.gpu) {
    const request = GPUAdapter.prototype.requestDevice;
    GPUAdapter.prototype.requestDevice = async function (descriptor) {
        report.adapter = [this.info.vendor, this.info.architecture, this.info.device, this.info.description].filter(Boolean).join(" ");
        const device = await request.call(this, descriptor);
        device.addEventListener("uncapturederror", (event) => report.errors.push(event.error.message));
        return device;
    };
}
</script>"""

# After it: the run's arguments, and what the program leaves behind.
TAIL = """
Module.arguments = ARGUMENTS;
Module.onAbort = (what) => { report.errors.push("abort: " + what); finish(); };
Module.onExit = async (code) => {
    report.exit = code;
    try { await send("/frame", Module.FS.readFile("/frame.png")); } catch { report.errors.push("the program wrote no frame"); }
    if (shown) await send("/canvas", await getShown());
    else report.errors.push("the program drew nothing into the canvas");
    report.status = code == 0 ? "" : document.getElementById("status").textContent;
    finish();
};
"""


# For the viewer's --pick: the scan as a file of the user's.
PICK = """
Module.preRun.push(async () => {
    Module.addRunDependency("scan");
    Module.viewer.files["NAME"] = new File([await (await fetch("scan/NAME")).blob()], "NAME");
    Module.removeRunDependency("scan");
});
"""


class Page(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def reply(self, body, kind):
        ranged = self.headers.get("Range", "")
        if ranged.startswith("bytes="):
            first, last = (int(number) for number in ranged[6:].split("-"))
            size, body = len(body), body[first:last + 1]
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {first}-{first + len(body) - 1}/{size}")
        else:
            self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_HEAD(self):
        self.do_GET()

    def do_GET(self):
        name = self.path.split("?")[0].lstrip("/")
        tile = map_server.get_tile(self.path)
        if tile is not None:
            self.reply(tile, "image/png")
            return
        file = self.server.files.get(name)
        if file is None and name.startswith("assets/"):
            file = (ROOT / urllib.parse.unquote(name)).resolve()
            file = file if file.is_file() and file.is_relative_to(ROOT / "assets") else None
        if file is None:
            self.send_error(404)
            return
        body = file.read_bytes()
        if name.endswith(".html"):
            text = body.decode()
            end = text.index("</script>", text.index("var Module"))
            text = text[:end] + TAIL.replace("ARGUMENTS", json.dumps(self.server.arguments)) + self.server.script + text[end:]
            body = text.replace("<head>", "<head>" + HEAD, 1).encode()
        self.reply(body, {".html": "text/html", ".js": "text/javascript", ".wasm": "application/wasm"}.get(file.suffix, "application/octet-stream"))

    def do_POST(self):
        self.server.results[self.path] = self.rfile.read(int(self.headers["Content-Length"]))
        self.reply(b"", "text/plain")
        if self.path == "/report":
            self.server.done.set()


def read_png(data):
    """An 8-bit RGB or RGBA PNG, as RASM writes them: width, height, channels and the rows' bytes."""
    at, packed = 8, b""
    while at < len(data):
        size, kind = struct.unpack(">I4s", data[at:at + 8])
        if kind == b"IHDR":
            width, height, _, color = struct.unpack(">IIBB", data[at + 8:at + 18])
        elif kind == b"IDAT":
            packed += data[at + 8:at + 8 + size]
        at += 12 + size
    channels = {2: 3, 6: 4}[color]
    raw, stride, rows = zlib.decompress(packed), width * channels, []
    above = bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        mode, row = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        for x in range(stride if mode else 0):
            left, up = row[x - channels] if x >= channels else 0, above[x]
            corner = above[x - channels] if x >= channels else 0
            if mode == 1:
                add = left
            elif mode == 2:
                add = up
            elif mode == 3:
                add = (left + up) // 2
            else:
                near = sorted((abs(left + up - corner - value), order, value) for order, value in enumerate((left, up, corner)))
                add = near[0][2]
            row[x] = (row[x] + add) & 255
        rows.append(row)
        above = row
    return width, height, channels, rows


def compare(page, reference, threshold, skip=(0, 0)):
    """The percent of pixels that differ by more than threshold in a color channel, and the largest difference.

    skip is the width and height of a part at the top left that is not compared.
    """
    if page[:2] != reference[:2]:
        return 100.0, 255
    differ = largest = 0
    for y, (a, b) in enumerate(zip(page[3], reference[3])):
        if y < skip[1]:
            a, b = a[skip[0] * page[2]:], b[skip[0] * reference[2]:]
        if a == b and page[2] == reference[2]:
            continue
        worst = [0] * (len(a) // page[2])
        for channel in range(3):
            worst = [max(w, abs(x - y)) for w, x, y in zip(worst, a[channel::page[2]], b[channel::reference[2]])]
        differ += sum(value > threshold for value in worst)
        largest = max(largest, *worst)
    return 100.0 * differ / (page[0] * page[1]), largest


def find_chrome(path):
    for name in [path] if path else CHROME:
        found = shutil.which(name)
        if found:
            return found
    sys.exit("No Chrome found: pass --chrome <path>.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--example", default="21_renderer", choices=["21_renderer", "24_map_tiles", "28_point_cloud", "40_web_model", "43_guide_labs", "rasm_viewer"])
    parser.add_argument("--scene", help="for 43_guide_labs: shadows, lights or edges")
    parser.add_argument("--scan", type=pathlib.Path, help="for rasm_viewer: a LAS or LAZ file; without --pick a COPC one")
    parser.add_argument("--pick", action="store_true", help="the page gets the scan as a file the user picked, not from an address")
    parser.add_argument("--color", choices=["height", "intensity", "class"], help="for rasm_viewer: color the scan by this, with the legend")
    parser.add_argument("--cut", choices=["box", "plane"], help="for rasm_viewer: cut the scan with this")
    parser.add_argument("--measure", action="append", help="for rasm_viewer: measure between these points, x,y,z/x,y,z. More than once for more")
    parser.add_argument("--link", help="for rasm_viewer, without --pick: open the page as a link to the scan, with this view after its address: view=x,y,z/x,y,z&color=height")
    parser.add_argument("--count", action="store_true", help="for rasm_viewer: count the points by class, and compare the numbers with the native program's: its output, "
                                                             "or beside --reference a .txt with it")
    parser.add_argument("--page", type=pathlib.Path, default=ROOT / "build/web/examples", help="the folder with the page")
    parser.add_argument("--preset", default={"darwin": "macOS-release", "win32": "x64-release"}.get(sys.platform, "linux-release"), help="the native build that has the pack and the example")
    parser.add_argument("--pack", type=pathlib.Path, help="the WGSL shader pack (default: the native build's)")
    parser.add_argument("--reference", type=pathlib.Path, help="the native program's frame (default: rendered here on its WebGPU backend)")
    parser.add_argument("--frames", type=int, help="default: 30, and 90 for 24_map_tiles, whose first tiles have come by then")
    parser.add_argument("--threshold", type=int, help="default: 3, and 16 for rasm_viewer")
    parser.add_argument("--max-pixels", type=float, help="default: 0.05, and 1.5 for rasm_viewer, without its panel, which has other text in a page")
    parser.add_argument("--lavapipe", action="store_true", help="Chrome on the system's Vulkan driver, which VK_DRIVER_FILES names (Linux)")
    parser.add_argument("--chrome", help="Chrome's executable")
    parser.add_argument("--timeout", type=int, default=120, help="seconds for the page's run")
    parser.add_argument("--out", type=pathlib.Path, default=ROOT / "build/web-test", help="gets page.png, canvas.png, native.png and console.txt")
    args = parser.parse_args()
    args.frames = args.frames or (90 if args.example == "24_map_tiles" else 30)

    examples = ROOT / "build" / args.preset / "examples"
    viewer = args.example == "rasm_viewer"
    args.threshold = (16 if viewer else 3) if args.threshold is None else args.threshold
    args.max_pixels = (1.5 if viewer else 0.05) if args.max_pixels is None else args.max_pixels
    if viewer != (args.scan is not None):
        sys.exit("rasm_viewer needs --scan, and only it takes one.")
    if (args.color or args.cut or args.measure or args.count or args.link) and not viewer:
        sys.exit("Only rasm_viewer takes --color, --cut, --measure, --link and --count.")
    if args.link and args.pick:
        sys.exit("--link names the scan by its address: leave out --pick.")
    flags = ["--headless", "--wait-for-loads", "--no-lods", "--frames", str(args.frames)]
    if args.scene:
        flags += ["--scene", args.scene]
    args.out.mkdir(parents=True, exist_ok=True)
    for old in ("page.png", "canvas.png", "console.txt"):
        (args.out / old).unlink(missing_ok=True)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Page)
    server.files = {file.name: file for file in args.page.glob(f"{args.example}.*")}
    server.files["shaders.wgsl.rpak"] = args.pack or examples / "cooked/shaders.wgsl.rpak"
    if viewer:  # the scan lies on a map of map_server.py's, with its hills
        for flag, kind in (("--map", "tiles"), ("--terrain", "heights")):
            flags += [flag, f"http://localhost:{server.server_address[1]}/{kind}/{{z}}/{{x}}/{{y}}.png"]
        if args.color:
            flags += ["--color", args.color]
        if args.cut:
            flags += ["--cut", args.cut]
        for points in args.measure or []:
            flags += ["--measure", points]
        if args.count:
            flags.append("--count")
    server.arguments = [*flags, "--out", "/frame.png"]
    server.script = link = ""
    if viewer:
        server.files.update({file.name: file for file in args.page.glob("rasm_viewer_reader.*")})
        server.files[f"scan/{args.scan.name}"] = args.scan
        address = f"http://localhost:{server.server_address[1]}/scan/{args.scan.name}"
        if args.link:
            link = f"#scan={address}&{args.link}"
        else:
            server.arguments.insert(0, args.scan.name if args.pick else address)
        server.script = PICK.replace("NAME", args.scan.name) if args.pick else ""
    server.results, server.done = {}, threading.Event()
    if f"{args.example}.html" not in server.files or not server.files["shaders.wgsl.rpak"].is_file():
        sys.exit("The page or its shader pack is missing: build the web preset, and a native build with RASM_WEBGPU for the pack.")
    threading.Thread(target=server.serve_forever, daemon=True).start()
    reference = args.reference
    if reference is None:
        reference = args.out / "native.png"
        program = [str(ROOT / "build" / args.preset / "apps/viewer/rasm_viewer"), str(args.scan.resolve())] if viewer else [str(examples / args.example)]
        program += ["--link", f"https://localhost/rasm_viewer.html{link}"] if link else []
        output = subprocess.run([*program, "--backend", "webgpu", *flags, "--out", str(reference)], check=True, stdout=subprocess.PIPE, encoding="utf-8").stdout
        reference.with_suffix(".txt").write_text(output, encoding="utf-8")

    options = ["--headless=new", "--no-first-run", "--no-default-browser-check", "--enable-unsafe-webgpu"]
    if args.lavapipe:
        options += ["--enable-features=Vulkan", "--use-vulkan=native", "--use-angle=vulkan", "--disable-vulkan-surface", "--ignore-gpu-blocklist"]
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile, open(args.out / "chrome.log", "wb") as log:
        chrome = subprocess.Popen([find_chrome(args.chrome), f"--user-data-dir={profile}", *options, f"http://localhost:{server.server_address[1]}/{args.example}.html{link}"],
                                  stdout=log, stderr=log, env=os.environ)
        try:
            end = time.monotonic() + args.timeout
            while not server.done.wait(1) and time.monotonic() < end and chrome.poll() is None:
                pass
            exited = chrome.poll()
        finally:
            chrome.terminate()
            try:
                chrome.wait(10)
            except subprocess.TimeoutExpired:
                chrome.kill()
                chrome.wait()
    server.shutdown()

    finished = server.done.is_set()
    report = json.loads(server.results.get("/report") or server.results.get("/progress") or b"{}")
    text = report.get("console", [])
    (args.out / "console.txt").write_text("".join(f"{kind}: {line}\n" for kind, line in text), encoding="utf-8")
    problems = list(report.get("errors", [])) + [line for kind, line in text if kind != "log" or "[error]" in line or "[warning]" in line]
    if not finished:
        why = f"Chrome ended with {exited}" if exited is not None else f"the page did not finish in {args.timeout} s"
        problems.append(f"{why}; its status line: {report.get('status')!r} (see {args.out / 'chrome.log'})")
    elif report.get("exit") != 0:
        problems.append(f"the program's exit code is {report.get('exit')}: {report.get('status', '')}")
    print(f"Chrome's adapter: {report.get('adapter', 'none')}")
    if args.count:
        page, wanted = (re.findall(r"^(\d+ points|class \d+: \d+)$", output, re.MULTILINE)
                        for output in ("\n".join(line for _, line in text), reference.with_suffix(".txt").read_text(encoding="utf-8")))
        print(f"The page counted {', '.join(page) or 'nothing'}")
        if page != wanted or not wanted:
            problems.append(f"the native program counted {', '.join(wanted) or 'nothing'}")
    native = read_png(reference.read_bytes())
    for path, name in (("/frame", "page.png"), ("/canvas", "canvas.png")):
        if path not in server.results:
            continue
        (args.out / name).write_bytes(server.results[path])
        percent, largest = compare(read_png(server.results[path]), native, args.threshold, (OPEN_PANEL if args.measure or args.link or args.count else PANEL) if viewer else (0, 0))
        print(f"{name}, frame {args.frames}: {percent:.3f} % of the pixels differ by more than {args.threshold} (at most {args.max_pixels} %), the largest difference is {largest}.")
        if percent > args.max_pixels:
            problems.append(f"{name} differs from the native program's frame (compare it in {args.out} with {reference})")
    for problem in problems:
        print(f"error: {problem}")
    print("FAILED" if problems else "The page's test passed.")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
