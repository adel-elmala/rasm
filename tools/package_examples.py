"""Build the examples as a folder that runs on its own, and pack it into a zip for the release page.

    python3 tools/package_examples.py --version 0.2.0       # writes build/rasm-examples-0.2.0-<system>.zip
                                      [--no-test]           # do not run the packed examples

It builds the Release preset in a build folder of its own (build/<preset>-package) with RASM_EXAMPLE_PORTABLE, every
backend of this system and no Tracy, whose client opens a network port. The zip holds the examples, the shared libraries
they load, shaders/, assets/ and cooked/, the licenses of what is inside, test_report.py and a README. Then it runs
test_report.py on an unpacked copy in a temporary folder, away from this repository.

The package has assets/ without cartoon-character, whose license is not known (LEFT_OUT). The bunny's is not known either,
but eight examples load it: that is to be settled before a release.
"""

import argparse
import glob
import os
import platform
import shutil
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
LEFT_OUT = ["models/gltf/cartoon-character", "generated"]

NEEDS = {
    "windows-x64": """A GPU driver with Vulkan 1.4. --backend d3d12 or --backend webgpu runs an example on another graphics API.

If Windows says that VCRUNTIME140_1.dll or MSVCP140.dll was not found, install Microsoft's Visual C++ runtime:
https://aka.ms/vc14/vc_redist.x64.exe""",
    "linux-x64": "A GPU driver with Vulkan 1.4.",
}
MAC_NEEDS = """macOS 26 on Apple silicon: the examples run on Metal 4. --backend vulkan runs one on Vulkan, with the Vulkan SDK's
KosmicKrisp driver installed.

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


def make_folder(build, folder, version):
    examples = os.path.join(build, "examples")
    os.makedirs(folder)
    for entry in sorted(os.listdir(examples)):
        path = os.path.join(examples, entry)
        name, extension = os.path.splitext(entry)
        if os.path.isfile(path) and name[:2].isdigit() and extension == (".exe" if WINDOWS else "") or extension == ".dll":
            shutil.copy2(path, folder)
    if WINDOWS:
        # Without d3d12SDKLayers.dll, the debug layer: it is for developers, and makes the examples validate on the GPU.
        os.makedirs(os.path.join(folder, "D3D12"))
        shutil.copy2(os.path.join(examples, "D3D12", "D3D12Core.dll"), os.path.join(folder, "D3D12"))
    # The install step puts the C API's libraries and the shared libraries that RASM loads in one folder, with the one
    # Slang loads at run time, which a build does not copy beside the examples. Outside Windows each looks for the others
    # beside itself.
    libraries = {"win32": "bin/*.dll", "darwin": "lib/*.dylib"}.get(sys.platform, "lib/*.so*")
    with tempfile.TemporaryDirectory() as prefix:
        run(["cmake", "--install", build, "--prefix", prefix])
        for path in glob.glob(os.path.join(prefix, *libraries.split("/"))):
            shutil.copy2(path, folder, follow_symlinks=False)
    shutil.copytree(os.path.join(examples, "cooked"), os.path.join(folder, "cooked"), ignore=shutil.ignore_patterns(".cache", "*.shard-*"))
    shutil.copytree(os.path.join(ROOT, "shaders"), os.path.join(folder, "shaders"))
    assets = os.path.join(ROOT, "assets")
    left_out = {os.path.join(assets, *path.split("/")) for path in LEFT_OUT}
    shutil.copytree(assets, os.path.join(folder, "assets"),
                    ignore=lambda base, names: [name for name in names if name == ".DS_Store" or os.path.join(base, name) in left_out])
    copy_licenses(build, os.path.join(folder, "licenses"))
    shutil.copy(os.path.join(ROOT, "tools", "test_report.py"), folder)
    with open(os.path.join(folder, "VERSION.txt"), "w", encoding="utf-8") as file:
        file.write(version + "\n")
    with open(os.path.join(folder, "README.txt"), "w", encoding="utf-8") as file:
        file.write(README % {"version": version, "needs": NEEDS.get(SYSTEM, MAC_NEEDS), "python": "python" if WINDOWS else "python3"})


def write_zip(folder, out):
    # Not shutil.make_archive, which loses the executables' permissions on some Python versions.
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
        for base, _, files in os.walk(folder):
            for file in sorted(files):
                path = os.path.join(base, file)
                archive.write(path, os.path.relpath(path, os.path.dirname(folder)))


def test_zip(out, name):
    """Unpacks the zip as a user does and runs every example from there."""
    with tempfile.TemporaryDirectory() as folder:
        if WINDOWS:
            with zipfile.ZipFile(out) as archive:
                archive.extractall(folder)
        else:
            run(["unzip", "-q", out, "-d", folder])     # it restores the permissions
        report = os.path.join(ROOT, "build", name + "-report.zip")
        return subprocess.run([sys.executable, os.path.join(folder, name, "test_report.py"), "--out", report], cwd=folder).returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--version", required=True, help="the release's version, such as 0.2.0, for the names and VERSION.txt")
    parser.add_argument("--no-test", action="store_true", help="do not run the packed examples")
    args = parser.parse_args()

    build = os.path.join(ROOT, "build", PRESET + "-package")
    run(["cmake", "--preset", PRESET, "-B", build, "-DRASM_EXAMPLE_PORTABLE=ON", "-DRASM_TRACY=OFF", "-DRASM_BUILD_TESTS=OFF"] + BACKENDS)
    run(["cmake", "--build", build])

    name = "rasm-examples-%s-%s" % (args.version, SYSTEM)
    folder = os.path.join(ROOT, "build", name)
    shutil.rmtree(folder, ignore_errors=True)
    make_folder(build, folder, args.version)
    out = folder + ".zip"
    write_zip(folder, out)
    print("Wrote %s (%.0f MB)." % (out, os.path.getsize(out) / 1e6))
    return 0 if args.no_test else test_zip(out, name)


if __name__ == "__main__":
    sys.exit(main())
