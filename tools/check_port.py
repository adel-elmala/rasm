"""Check the vcpkg port (ports/rasm): build it from this checkout, then build and run programs against it.

    python tools/check_port.py [--features metal] [--work <folder>]

The port downloads a release's source. This builds the last commit (HEAD) of this checkout instead, so the port is checked
before its release exists:

1. `git archive HEAD` and a copy of ports/ go into the work folder (build/port, emptied first), and the copied rasm port
   reads that source.
2. tests/consumer is configured twice, for rasm::rasm and rasm::renderer, with vcpkg's toolchain and a manifest that asks
   for the port alone, as an application's would. vcpkg picks the compiler that builds the port.
3. Both programs run.

It needs VCPKG_ROOT, Ninja, and Clang for the programs. Exit code 0 when everything passes.
"""

import argparse
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOWNLOAD = re.compile(r"vcpkg_from_github\(.*?\n\)\n", re.S)


def run(command):
    print("+ " + " ".join(command), flush=True)
    result = subprocess.run(command)
    if result.returncode != 0:
        sys.exit(f"FAIL: {' '.join(command)} exited with {result.returncode}")


def git(*arguments):
    return subprocess.run(["git", "-C", REPO, *arguments], capture_output=True, check=True).stdout


def write_json(path, value):
    with open(path, "w", encoding="utf-8") as f:
        json.dump(value, f, indent=2)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--features", default="", help="features of the port on top of its default ones, such as metal,webgpu")
    parser.add_argument("--work", default=os.path.join(REPO, "build", "port"), help="the work folder, emptied first")
    args = parser.parse_args()
    if "VCPKG_ROOT" not in os.environ:
        sys.exit("FAIL: VCPKG_ROOT is not set")

    work = os.path.abspath(args.work)
    shutil.rmtree(work, ignore_errors=True)
    source = os.path.join(work, "source")
    with tarfile.open(fileobj=io.BytesIO(git("archive", "HEAD"))) as archive:
        archive.extractall(source)
    ports = os.path.join(work, "ports")
    shutil.copytree(os.path.join(source, "ports"), ports)

    portfile = os.path.join(ports, "rasm", "portfile.cmake")
    with open(portfile, encoding="utf-8") as f:
        text = f.read()
    # The tree's hash makes vcpkg build the port again when the source changed: it hashes the port's files, not the source.
    tree = git("rev-parse", "HEAD^{tree}").decode().strip()
    text, found = DOWNLOAD.subn(f'set(SOURCE_PATH "{source.replace(os.sep, "/")}") # {tree}\n', text)
    if found != 1:
        sys.exit(f"FAIL: {portfile} does not download its source with one vcpkg_from_github")
    with open(portfile, "w", encoding="utf-8") as f:
        f.write(text)

    manifest = os.path.join(work, "manifest")
    os.makedirs(manifest)
    features = [f for f in args.features.split(",") if f]
    write_json(os.path.join(manifest, "vcpkg.json"), {"name": "consumer", "version": "1.0", "dependencies": [
        {"name": "rasm", "features": features},
        # SDL's D-Bus without systemd. Only the application's own manifest can turn a default feature off.
        {"name": "dbus", "default-features": False, "platform": "linux"},
    ]})
    write_json(os.path.join(manifest, "vcpkg-configuration.json"), {"overlay-ports": ["../ports"], "overlay-triplets": ["../source/cmake/triplets"]})

    for component in ("rasm", "renderer"):
        build = os.path.join(work, component)
        run(["cmake", "-S", os.path.join(source, "tests", "consumer"), "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
             f"-DRASM_CONSUMER={component}", "-DCMAKE_CXX_COMPILER=clang++",
             f"-DCMAKE_TOOLCHAIN_FILE={os.path.join(os.environ['VCPKG_ROOT'], 'scripts', 'buildsystems', 'vcpkg.cmake')}",
             f"-DVCPKG_MANIFEST_DIR={manifest}", f"-DVCPKG_INSTALLED_DIR={os.path.join(work, 'installed')}"])
        run(["cmake", "--build", build])
        run([os.path.join(build, f"consumer_{component}" + (".exe" if sys.platform == "win32" else ""))])
    print("OK: the port builds, and programs build and run against it.")


if __name__ == "__main__":
    main()
