"""Build the examples, the viewer and the fox game as three folders that run on their own, and pack each into a zip for the
release page.

    python3 tools/package_examples.py --version 0.2.0       # writes build/rasm-examples-0.2.0-<system>.zip, and the
                                      [--no-test]           # same for rasm-viewer and rasm-fox-game
                                                            # --no-test: do not run the packed programs

It builds the Release preset in a build folder of its own (build/<preset>-package) with RASM_EXAMPLE_PORTABLE, every
backend of this system (on macOS without WebGPU) and no Tracy, whose client opens a network port. The examples' zip holds them, the shared libraries
they load, shaders/, assets/ and cooked/, the licenses of what is inside, test_report.py and a README. The viewer's holds
the program (apps/viewer), its libraries, shaders/, the licenses and a README, and so does the game's (apps/fox_game), with
its assets. Then it runs test_report.py on an unpacked copy of the first, opens a small scan with the viewer and plays a
moment of the game's demo, in temporary folders away from this repository.

The package has assets/ without cartoon-character, whose license is not known (LEFT_OUT).
"""

import argparse
import glob
import math
import os
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WINDOWS = sys.platform == "win32"
if WINDOWS:
    PRESET, SYSTEM, BACKENDS = "x64-release", "windows-x64", ["-DRASM_D3D12=ON", "-DRASM_WEBGPU=ON"]
elif sys.platform == "darwin":
    PRESET, SYSTEM, BACKENDS = "macOS-release", "macos-" + platform.machine(), ["-DRASM_METAL=ON"]
else:
    PRESET, SYSTEM, BACKENDS = "linux-release", "linux-x64", []
GAME_ASSETS = ["models/gltf/Fox"]
LEFT_OUT = ["models/gltf/cartoon-character", "generated"]

NEEDS = {
    "windows-x64": """A GPU driver with Vulkan 1.4. --backend d3d12 or --backend webgpu runs a program on another graphics API.

If Windows says that VCRUNTIME140_1.dll or MSVCP140.dll was not found, install Microsoft's Visual C++ runtime:
https://aka.ms/vc14/vc_redist.x64.exe""",
    "linux-x64": "A GPU driver with Vulkan 1.4.",
}
MAC_NEEDS = """macOS 26 on Apple silicon, for Metal 4. --backend vulkan runs a program on Vulkan, with the Vulkan SDK's KosmicKrisp
driver installed.

The programs are not signed by a registered developer, so macOS blocks them after a download. If you trust this
download, allow them once, in the Terminal, from this folder:

    xattr -dr com.apple.quarantine ."""

README = """RASM %(version)s, the examples
https://github.com/adel-elmala/rasm

Each program in this folder shows one part of the engine. Start with 02_gltf, 05_city or 28_point_cloud. The first start
compiles the shaders and takes a few seconds longer. What each example shows, and its keys, is at the top of its source:
https://github.com/adel-elmala/rasm/tree/main/examples

You need
--------
%(needs)s

Tell us how it ran
------------------
With Python 3.8 or newer, this runs every example without a window and writes a report to attach to a GitHub issue. It
sends nothing:

    %(python)s test_report.py

https://github.com/adel-elmala/rasm/issues/new?template=platform_report.yml

Licenses
--------
RASM is under the MIT license. licenses/ holds it and the licenses of the libraries inside. The models'
licenses are beside them in assets/.
"""

VIEWER_README = """RASM Viewer %(version)s
https://github.com/adel-elmala/rasm/tree/main/apps/viewer

Opens a LiDAR scan, a LAS or LAZ file, shows it on a map and measures it. Start rasm_viewer and drop the file on its
window, or give it the file or the web address of a COPC file:

    %(program)s scan.laz
    %(program)s https://s3.amazonaws.com/hobu-lidar/autzen-classified.copc.laz

The file or the address comes first, before any option: %(program)s scan.laz --backend vulkan

Keep the files of this folder together: the program needs them. The first start compiles the shaders and takes a few
seconds longer.

The scan stays on this computer. The map's images come from OpenStreetMap and the hills' heights from Terrain Tiles on
AWS, which therefore learn the area you look at. "Map" and "Terrain" in the panel turn them off.

You need
--------
%(needs)s

Something is wrong or missing?
------------------------------
https://github.com/adel-elmala/rasm/issues/new

Licenses
--------
RASM and its viewer are under the MIT license. licenses/ holds it and the licenses of the libraries inside.
"""


GAME_README = """RASM Fox Game %(version)s
https://github.com/adel-elmala/rasm/tree/main/apps/fox_game

A small game. A fox wakes in walled ruins before dawn: light all five lanterns to open the gate to the morning, and run
from the shades that hunt you. Start rasm_fox_game.

    W A S D       run (hold Shift to walk)
    Space         jump
    mouse         turn the camera; Tab lets go of the mouse and takes it again
    R             start over
    M             sound off and on
    Escape        quit

Keep the files of this folder together: the program needs them. The first start compiles the shaders and takes a few
seconds longer.

You need
--------
%(needs)s

Licenses
--------
RASM and the game are under the MIT license. licenses/ holds it and the licenses of the libraries inside. The fox's
license is beside it in assets/.
"""


def run(command, **options):
    print("+ " + " ".join(command), flush=True)
    subprocess.run(command, cwd=ROOT, check=True, **options)


def copy_licenses(build, target):
    os.makedirs(target)
    shutil.copy(os.path.join(ROOT, "LICENSE"), os.path.join(target, "rasm.txt"))
    for path in sorted(glob.glob(os.path.join(build, "vcpkg_installed", "*", "share", "*", "copyright"))):
        shutil.copy(path, os.path.join(target, os.path.basename(os.path.dirname(path)) + ".txt"))
    # Of the libraries built into Slang and Dawn, and of dxil.dll, whose vcpkg ports install only their own license.
    extra = os.path.join(ROOT, "tools", "package_licenses")
    for path in glob.glob(os.path.join(extra, "*.txt")) + (glob.glob(os.path.join(extra, "windows", "*.txt")) if WINDOWS else []):
        shutil.copy(path, target)


def copy_programs(build, source, folder, is_program, with_c_api):
    """Copies the programs of a build folder and everything they load except assets."""
    os.makedirs(folder)
    for entry in sorted(os.listdir(source)):
        path = os.path.join(source, entry)
        name, extension = os.path.splitext(entry)
        if os.path.isfile(path) and is_program(name) and extension == (".exe" if WINDOWS else "") or extension == ".dll":
            shutil.copy2(path, folder)
    if WINDOWS:
        # Without d3d12SDKLayers.dll, the debug layer: it is for developers, and makes the examples validate on the GPU.
        os.makedirs(os.path.join(folder, "D3D12"))
        shutil.copy2(os.path.join(source, "D3D12", "D3D12Core.dll"), os.path.join(folder, "D3D12"))
    # The install step puts the C API's libraries and the shared libraries that RASM loads in one folder, with the one
    # Slang loads at run time, which a build does not copy beside the programs. Outside Windows each looks for the others
    # beside itself.
    libraries = {"win32": "bin/*.dll", "darwin": "lib/*.dylib"}.get(sys.platform, "lib/*.so*")
    with tempfile.TemporaryDirectory() as prefix:
        run(["cmake", "--install", build, "--prefix", prefix])
        for path in glob.glob(os.path.join(prefix, *libraries.split("/"))):
            if with_c_api or "rasm_c" not in os.path.basename(path):
                shutil.copy2(path, folder, follow_symlinks=False)
    shutil.copytree(os.path.join(ROOT, "shaders"), os.path.join(folder, "shaders"))
    copy_licenses(build, os.path.join(folder, "licenses"))


def write_text(folder, name, text):
    with open(os.path.join(folder, name), "w", encoding="utf-8") as file:
        file.write(text)


def make_examples(build, folder, version):
    examples = os.path.join(build, "examples")
    copy_programs(build, examples, folder, lambda name: name[:2].isdigit(), True)
    shutil.copytree(os.path.join(examples, "cooked"), os.path.join(folder, "cooked"), ignore=shutil.ignore_patterns(".cache", "*.shard-*"))
    assets = os.path.join(ROOT, "assets")
    left_out = {os.path.join(assets, *path.split("/")) for path in LEFT_OUT}
    shutil.copytree(assets, os.path.join(folder, "assets"),
                    ignore=lambda base, names: [name for name in names if name == ".DS_Store" or os.path.join(base, name) in left_out])
    shutil.copy(os.path.join(ROOT, "tools", "test_report.py"), folder)
    write_text(folder, "VERSION.txt", version + "\n")
    write_text(folder, "README.txt", README % {"version": version, "needs": NEEDS.get(SYSTEM, MAC_NEEDS), "python": "python" if WINDOWS else "python3"})


def make_viewer(build, folder, version):
    copy_programs(build, os.path.join(build, "apps", "viewer"), folder, lambda name: name == "rasm_viewer", False)
    program = "rasm_viewer.exe" if WINDOWS else "./rasm_viewer"
    write_text(folder, "README.txt", VIEWER_README % {"version": version, "needs": NEEDS.get(SYSTEM, MAC_NEEDS), "program": program})


def make_game(build, folder, version):
    copy_programs(build, os.path.join(build, "apps", "fox_game"), folder, lambda name: name == "rasm_fox_game", False)
    for path in GAME_ASSETS:
        shutil.copytree(os.path.join(ROOT, "assets", *path.split("/")), os.path.join(folder, "assets", *path.split("/")), ignore=shutil.ignore_patterns(".DS_Store"))
    write_text(folder, "README.txt", GAME_README % {"version": version, "needs": NEEDS.get(SYSTEM, MAC_NEEDS)})


def write_zip(folder, out):
    # Not shutil.make_archive, which loses the executables' permissions on some Python versions.
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        for base, _, files in os.walk(folder):
            for file in sorted(files):
                path = os.path.join(base, file)
                archive.write(path, os.path.relpath(path, os.path.dirname(folder)))


def unpack(out, folder):
    """Unpacks a zip as a user does."""
    if WINDOWS:
        with zipfile.ZipFile(out) as archive:
            archive.extractall(folder)
    else:
        run(["unzip", "-q", out, "-d", folder])     # it restores the permissions


def test_examples(out, name):
    """Runs every example of the unpacked zip."""
    with tempfile.TemporaryDirectory() as folder:
        unpack(out, folder)
        report = os.path.join(ROOT, "build", name + "-report.zip")
        return subprocess.run([sys.executable, os.path.join(folder, name, "test_report.py"), "--out", report], cwd=folder).returncode


def write_scan(path):
    """A LAS 1.2 file of 40,000 points in color. It names no coordinate system, so the viewer asks for no map."""
    side = 200
    points = [(x * 100, y * 100, int(500 * math.sin(x / 20) * math.cos(y / 20))) for y in range(side) for x in range(side)]
    header = struct.pack("<4sHHIHH8sBB32s32sHHHIIBHI5I", b"LASF", 0, 0, 0, 0, 0, b"", 1, 2, b"", b"package_examples.py", 1, 2026, 227, 227, 0,
                         2, 26, len(points), len(points), 0, 0, 0, 0)
    header += struct.pack("<12d", 0.01, 0.01, 0.01, 0, 0, 0, (side - 1), 0, (side - 1), 0, 5, -5)
    with open(path, "wb") as file:
        file.write(header)
        for x, y, z in points:
            file.write(struct.pack("<iiiHBBbBHHHH", x, y, z, 0, 9, 2, 0, 0, 0, x * 3, y * 3, 30000))


def test_viewer(out, name):
    """Opens a scan with the viewer of the unpacked zip, without a window."""
    with tempfile.TemporaryDirectory() as folder:
        unpack(out, folder)
        scan = os.path.join(folder, "scan.las")
        write_scan(scan)
        image = os.path.join(ROOT, "build", name + ".png")
        if os.path.exists(image):
            os.remove(image)
        program = os.path.join(folder, name, "rasm_viewer.exe" if WINDOWS else "rasm_viewer")
        result = subprocess.run([program, scan, "--headless", "--wait-for-loads", "--frames", "60", "--out", image], cwd=folder,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        passed = result.returncode == 0 and os.path.exists(image)
        print(("The viewer opened the scan: look at %s." % image) if passed else result.stdout + "\nThe viewer failed (exit code %d)." % result.returncode)
        return 0 if passed else 1


def test_game(out, name):
    """Plays a moment of the demo with the game of the unpacked zip, without a window."""
    with tempfile.TemporaryDirectory() as folder:
        unpack(out, folder)
        image = os.path.join(ROOT, "build", name + ".png")
        if os.path.exists(image):
            os.remove(image)
        program = os.path.join(folder, name, "rasm_fox_game.exe" if WINDOWS else "rasm_fox_game")
        result = subprocess.run([program, "--headless", "--wait-for-loads", "--skip", "20", "--frames", "60", "--out", image], cwd=folder,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        passed = result.returncode == 0 and os.path.exists(image)
        print(("The game played: look at %s." % image) if passed else result.stdout + "\nThe game failed (exit code %d)." % result.returncode)
        return 0 if passed else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--version", required=True, help="the release's version, such as 0.2.0, for the names and VERSION.txt")
    parser.add_argument("--no-test", action="store_true", help="do not run the packed programs")
    args = parser.parse_args()

    build = os.path.join(ROOT, "build", PRESET + "-package")
    run(["cmake", "--preset", PRESET, "-B", build, "-DRASM_EXAMPLE_PORTABLE=ON", "-DRASM_TRACY=OFF", "-DRASM_BUILD_TESTS=OFF", "-DRASM_BUILD_VIEWER=ON", "-DRASM_BUILD_GAME=ON"] + BACKENDS)
    run(["cmake", "--build", build])

    failed = 0
    for package, make, test in [("viewer", make_viewer, test_viewer), ("fox-game", make_game, test_game), ("examples", make_examples, test_examples)]:
        name = "rasm-%s-%s-%s" % (package, args.version, SYSTEM)
        folder = os.path.join(ROOT, "build", name)
        shutil.rmtree(folder, ignore_errors=True)
        make(build, folder, args.version)
        out = folder + ".zip"
        write_zip(folder, out)
        print("Wrote %s (%.0f MB)." % (out, os.path.getsize(out) / 1e6))
        if not args.no_test:
            failed |= test(out, name)
    return failed


if __name__ == "__main__":
    sys.exit(main())
