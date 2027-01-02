#!/usr/bin/env python3
"""Run RASM's golden-image tests (rasm_image_tests) on lavapipe, the driver their goldens come from, or on another
backend against the same goldens.

    python tools/image_tests.py --lavapipe                      # run every test, print a table
    python tools/image_tests.py --lavapipe --update             # render new goldens into tests/golden/lavapipe
    python tools/image_tests.py --lavapipe --update --scenes sponza,taa
    python tools/image_tests.py --backend d3d12 --warp          # D3D12 on WARP, as CI runs it on main
    python tools/image_tests.py --backend d3d12 --warp --suite pr   # as CI runs it on a pull request
    python tools/image_tests.py --backend d3d12 --jobs 4        # D3D12 on this machine's GPU, in 4 processes
    python tools/image_tests.py --backend webgpu --lavapipe     # WebGPU: Dawn's Vulkan backend on lavapipe, as CI runs it weekly
    python tools/image_tests.py --backend webgpu --lavapipe --suite pr  # as CI runs it on a pull request and on main
    python tools/image_tests.py --backend webgpu --dawn d3d12   # WebGPU: Dawn's D3D12 backend on this machine's GPU
    python tools/image_tests.py --backend webgpu                # on a Mac: Dawn's Metal backend

--lavapipe downloads (once) and runs a third-party Mesa build: lavapipe, Mesa's CPU Vulkan driver, from
mesa-dist-win 26.3.0, pinned by its SHA-256. Nothing is downloaded or run without that flag. It works on Windows
(mesa-dist-win is a Windows build), and needs 7-Zip (7z) or a tar that reads .7z archives on the PATH. On Linux it downloads
no driver and runs the lavapipe of the system's Mesa. The Vulkan backend runs only on it.

--warp (with --backend d3d12) downloads (once) and runs WARP, Microsoft's CPU D3D12 rasterizer, from the
Microsoft.Direct3D.WARP NuGet package 1.0.22, pinned by its SHA-256, for testing only (it is not shipped with RASM):
RASM_D3D12_WARP names its d3d10warp.dll, which the D3D12 device loads before it is made. Without --warp D3D12 runs on
the GPU. D3D12 runs every test against the same goldens, with D3D12 tolerances written beside each test. It reads the
renderer's shaders from a DXIL pack newer than shaders/ and rasm-cook: example 34's
(build/<preset>/examples/cooked/shaders.dxil.rpak, which the build cooks with RASM_D3D12) or tools/dxil_check.py's
(build/dxil/shaders.rpak), so DXC compiles none of them. WebGPU reads example 34's WGSL pack (shaders.wgsl.rpak) if it is as new.

--backend webgpu runs every test through Dawn but the ones WebGPU cannot draw, each listed with its reason (skip), with
WebGPU tolerances written beside the tests that need them, on the Dawn backend --dawn names (RASM_WEBGPU_BACKEND): vulkan
or d3d12, the default, on Windows, metal on macOS; --lavapipe runs Dawn's Vulkan backend on lavapipe. It needs a build with -DRASM_WEBGPU=ON.

--suite pr runs PR_SUITE, one or two tests per feature and path, which CI runs on WARP and on WebGPU for a pull request, and
on WebGPU for a push to main too; the weekly and manual runs run every test, and so do pushes to main on WARP.

--jobs N runs the tests in N processes at once, each a share of them; a test stays in the process of the test it is
compared with (rasm_image_tests --list). The shares are balanced by the time each test took on CI (TEST_SECONDS) for
WebGPU on lavapipe and D3D12 on WARP, and by test count otherwise. WARP and lavapipe each draw on several threads, so the gain is less than N
(docs/guides/image-tests.html).

--shard K/N runs the K-th of N shares of the tests (each of them --jobs processes), so N machines can split one run, as
CI does: every machine deals the same shares from the same list.

The script also fetches Sponza, which the sponza test draws, from a pinned commit of KhronosGroup/glTF-Sample-Assets,
checked by SHA-256, into build/test-assets/. Its license (CRYENGINE Limited License) does not allow it in the repository.

A failed test leaves actual.png, expected.png and diff.png in build/<preset>/image-tests/<test>/.
"""

import argparse
import hashlib
import time
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import urllib.error
import urllib.request
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TEST_ASSETS = ROOT / "build" / "test-assets"
DXIL_PACK = ROOT / "build" / "dxil" / "shaders.rpak"

MESA_VERSION = "26.3.0"
MESA_URL = f"https://github.com/pal1000/mesa-dist-win/releases/download/{MESA_VERSION}/mesa3d-{MESA_VERSION}-release-msvc.7z"
MESA_SHA256 = "c505fcc77e8f63a09d7ddac086591d2f542c0698d37fc9e3094685a34d0d9991"
# lavapipe's settings that change pixels. The vector width is the JIT's SIMD width, which follows the CPU otherwise;
# the thread count did not change a pixel on the CI runner (docs/guides/image-tests.html).
LAVAPIPE_ENV = {"LP_NATIVE_VECTOR_WIDTH": "256"}

WARP_VERSION = "1.0.22"
WARP_URL = f"https://api.nuget.org/v3-flatcontainer/microsoft.direct3d.warp/{WARP_VERSION}/microsoft.direct3d.warp.{WARP_VERSION}.nupkg"
WARP_SHA256 = "afc058f4d1066edc4231a38f3ab3592b1930f7287d4ac700e6a056e0874bb0be"

# --suite pr: one or two tests per feature and path, for pull requests on WARP, where all 103 take half an hour, and for
# pull requests and pushes to main on WebGPU on lavapipe, where they take about 2 hours. The whole list runs on pushes to main
# on WARP, and weekly and by hand on both (.github/workflows/ci.yml). A test compared with another (sameAs) renders that one too.
PR_SUITE = [
    "backend_clear", "backend_fullscreen", "backend_present",   # a RenderContext alone, and a window's swapchain
    "backend_present_mailbox", "backend_present_immediate",     # vsync off
    "backend_texture", "backend_storage",                       # bindless textures, samplers, a storage image
    "render_graph", "compute",                                  # examples 01 and 04's graphs
    "helmet_ibl", "materials", "many_lights", "local_shadows", "soft_shadows",  # the GPU-driven scene, IBL, clustered lights, shadows
    "no_light", "flat_normals",                                 # a mesh without normals
    "deep_zoom", "deep_zoom_flat",                              # the same in a deep orthographic zoom (D88)
    "texture_settings",                                         # sampler wrap modes, a turned normal map
    "occlusion_ortho",                                          # ambient occlusion
    "bloom_firefly",                                            # bloom
    "environment_shadows",                                      # environment shadows
    "fog",                                                      # fog on every kind of surface
    "auto_exposure",                                            # auto exposure
    "msaa4", "points_msaa4",                                    # MSAA, alpha-to-coverage
    "labels_taa",                                               # TAA, labels
    "mesh_helmet",                                              # mesh shaders
    "points",                                                   # compute points (64-bit atomics)
    "glyphs",                                                   # glyphs, indirect first instance
    "clip",                                                     # clip planes: meshes, points, a see-through material
    "weighted_ortho",                                           # weighted blended transparency
    "particles", "particles_far",                               # particles, far from the origin
    "decals",
    "animation_blend", "attachments",                           # the animation blend kernel (B45), attachments
    "export_labels", "export_labels_single",                    # tiled export, one tile against tiles
    "far_shadows", "views",
    "picking",                                                  # a pick's object and position (B66)
]

# What a test cost on CI's runner, in seconds, for the tests over a quarter of a minute: --jobs and --shard deal the
# tests by it for WebGPU on lavapipe and D3D12 on WARP. One process compiles each pipeline once (on lavapipe, Dawn's uber
# shaders in LLVM, P46; on WARP, the DXIL in WARP's JIT), so a test costs what it is the first of its process to need: a
# family (glyphs, weighted, decals, ...) costs minutes once. The PR suite's tests are as they ran in it, the others as in
# the full run. A test left out counts 10 s; a stale number only makes the shares less even.
TEST_SECONDS = {
    "webgpu-lavapipe": {
        "render_graph": 274, "msaa4": 895, "labels_taa": 670, "glyphs": 769, "clip": 1030, "weighted_ortho": 961, "export_labels": 764,
        "decals": 408, "attachments": 329, "particles": 304, "materials": 128, "animation_blend": 95, "points": 56,
        "points_msaa4": 38,
        "sponza": 96, "alpha_modes": 113, "taa": 169, "debug_normals": 96, "particles_taa": 233, "decals_taa": 290,
        "decals_msaa4": 251, "vectors_taa": 207, "points_taa": 78, "glyphs_msaa4": 201, "glyphs_taa": 238, "weighted": 456,
        "weighted_msaa4": 642, "weighted_taa": 600, "points_taa_triangles": 75, "meshlet_sponza": 89, "mesh_sponza": 72,
        "mesh_msaa4": 80, "export_weighted": 1420, "export_points": 201, "export_grid": 95, "export_far_labels": 114,
    },
    "d3d12-warp": {
        "render_graph": 66, "materials": 19, "many_lights": 115, "msaa4": 50, "points_msaa4": 72, "labels_taa": 105,
        "mesh_helmet": 31, "glyphs": 42, "clip": 206, "weighted_ortho": 228, "decals": 60, "animation_blend": 173, "attachments": 356,
        "export_labels": 28,
        "sponza": 59, "alpha_modes": 36, "sponza_msaa4": 36, "taa": 44, "ktx2": 30, "cooked_helmet": 19, "skinning": 78,
        "attachments_taa": 16, "particles_taa": 15, "decals_taa": 66, "decals_msaa4": 52, "views_shadows": 16,
        "vectors_taa": 38, "picking_taa": 16, "ortho_taa": 17, "points_taa": 19, "glyphs_msaa4": 19, "glyphs_taa": 29,
        "weighted": 92, "weighted_msaa4": 104, "weighted_taa": 110, "points_taa_triangles": 16, "meshlet_sponza": 36,
        "mesh_sponza": 58, "mesh_msaa4": 87, "mesh_taa": 38, "far_taa": 17, "export_weighted": 33,
    },
}

SPONZA_COMMIT = "e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea"
SPONZA_URL = f"https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/{SPONZA_COMMIT}/Models/Sponza/glTF/"
SPONZA_GLTF_SHA256 = "646c10cbc8fab990ca29f363e90e2d65155f3a3569506852eb1434a9465b9501"
# The SHA-256 of the lines "<file> <sha256>" of every file Sponza.gltf names, sorted by file name.
SPONZA_FILES_SHA256 = "5565af32695eca2a9912d62b2ad6a6f8f85f8c28ae3769454c1df9af6b14d3db"


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def download(url, path):
    path.parent.mkdir(parents=True, exist_ok=True)
    partial = path.with_name(path.name + ".part")
    print(f"  downloading {url}")
    for wait in (5, 15, 30, None):  # seconds before the next try; a busy server answers again soon
        try:
            with urllib.request.urlopen(url, timeout=60) as response, open(partial, "wb") as out:
                shutil.copyfileobj(response, out)
            break
        except OSError as error:  # urllib's errors and the timeouts are OSErrors
            if wait is None or (isinstance(error, urllib.error.HTTPError) and error.code < 500 and error.code != 429):
                raise
            print(f"  {error}: trying again in {wait} s")
            time.sleep(wait)
    partial.replace(path)


def fetch_checked(url, path, expected):
    if not path.exists() or sha256(path) != expected:
        download(url, path)
    found = sha256(path)
    if found != expected:
        sys.exit(f"{path.name}: SHA-256 {found}, expected {expected}. Not used.")


def fetch_sponza():
    folder = TEST_ASSETS / "Sponza" / "glTF"
    gltf = folder / "Sponza.gltf"
    fetch_checked(SPONZA_URL + "Sponza.gltf", gltf, SPONZA_GLTF_SHA256)
    model = json.loads(gltf.read_text(encoding="utf-8"))
    names = sorted({b["uri"] for b in model.get("buffers", [])} | {i["uri"] for i in model.get("images", []) if "uri" in i})
    for name in names:
        if "/" in name or "\\" in name or name.startswith("."):
            sys.exit(f"Sponza.gltf names an unexpected file: {name}")
        if not (folder / name).exists():
            download(SPONZA_URL + name, folder / name)
    lines = "".join(f"{name} {sha256(folder / name)}\n" for name in names)
    found = hashlib.sha256(lines.encode()).hexdigest()
    if found != SPONZA_FILES_SHA256:
        sys.exit(f"Sponza's files hash to {found}, expected {SPONZA_FILES_SHA256}. Delete {folder} to fetch them again.")
    return gltf


def extract_7z(archive, folder):
    for tool in (["7z", "x", "-y", f"-o{folder}", str(archive)], ["tar", "-xf", str(archive), "-C", str(folder)]):
        if shutil.which(tool[0]) and subprocess.run(tool, stdout=subprocess.DEVNULL).returncode == 0:
            return
    sys.exit(f"Can't extract {archive}: install 7-Zip (7z on the PATH).")


# lavapipe's manifest of the Linux system's own Mesa (Ubuntu's mesa-vulkan-drivers): no pinned version, unlike Windows'.
def find_system_lavapipe():
    icds = [icd for folder in ("/usr/share", "/usr/local/share", "/etc") for icd in sorted(Path(folder, "vulkan", "icd.d").glob("lvp_icd*.json"))]
    if not icds:
        sys.exit("No lavapipe on this system: install Mesa's Vulkan drivers (Ubuntu: mesa-vulkan-drivers).")
    return icds[0]


def fetch_lavapipe():
    if sys.platform.startswith("linux"):
        return find_system_lavapipe()
    if os.name != "nt":
        sys.exit("--lavapipe uses mesa-dist-win, a Windows build. On another OS, point VK_DRIVER_FILES at a lavapipe of Mesa "
                 f"{MESA_VERSION} yourself and run the rasm_image_tests executable.")
    folder = TEST_ASSETS / f"mesa-{MESA_VERSION}"
    archive = folder / "mesa.7z"
    fetch_checked(MESA_URL, archive, MESA_SHA256)
    icds = list(folder.glob("x/**/lvp_icd.x86_64.json"))
    if not icds:
        partial = folder / "x.part"
        shutil.rmtree(partial, ignore_errors=True)
        partial.mkdir(parents=True)
        extract_7z(archive, partial)
        shutil.rmtree(folder / "x", ignore_errors=True)
        partial.rename(folder / "x")
        icds = list(folder.glob("x/**/lvp_icd.x86_64.json"))
    if not icds:
        sys.exit(f"No lvp_icd.x86_64.json in {archive}.")
    return icds[0]


# The package's x64 d3d10warp.dll, taken out of the .nupkg (a zip) into a folder of its own.
def fetch_warp():
    if os.name != "nt":
        sys.exit("--warp is WARP for Windows' D3D12.")
    folder = TEST_ASSETS / f"warp-{WARP_VERSION}"
    package = folder / "warp.nupkg"
    fetch_checked(WARP_URL, package, WARP_SHA256)
    dll = folder / "x64" / "d3d10warp.dll"
    if not dll.exists():
        with zipfile.ZipFile(package) as archive:
            data = archive.read("build/native/bin/x64/d3d10warp.dll")
        dll.parent.mkdir(parents=True, exist_ok=True)
        partial = dll.with_name(dll.name + ".part")
        partial.write_bytes(data)
        partial.replace(dll)
    return dll


# The selected tests in count shards of whole groups (rasm_image_tests --list: a test and those compared with it, the
# exports), the costliest first (seconds, 10 for a test seconds leaves out) onto the shard that costs least so far, each
# shard in the tests' own order, the costliest shard first. A shard is empty when there are fewer groups than shards.
# The same list, seconds and count deal the same shards, on any machine.
def make_shards(exe, selected, count, seconds):
    listed = subprocess.run([str(exe), "--list"], capture_output=True, text=True, check=True).stdout.split()
    if not listed:
        sys.exit(f"{exe} --list printed no test, with exit code 0 (C27).")
    groups = {}
    for name, group in zip(listed[0::2], listed[1::2]):
        if selected is None or name in selected:
            groups.setdefault(group, []).append(name)

    def cost(names):
        return sum(seconds.get(name, 10) for name in names)

    shards = [[] for _ in range(count)]
    for names in sorted(groups.values(), key=cost, reverse=True):
        min(shards, key=cost).extend(names)
    order = {name: i for i, name in enumerate(listed[0::2])}
    return [sorted(shard, key=order.get) for shard in sorted(shards, key=cost, reverse=True)]


# One rasm_image_tests process. After timeout seconds (None: no limit) it is stopped and fails, and its log ends with the
# test that was running: the first of names without a result line.
def run_tests(command, env, names, timeout):
    try:
        return subprocess.run(command, cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=timeout)
    except subprocess.TimeoutExpired as stopped:
        log = stopped.stdout or ""
        if isinstance(log, bytes):   # as Python gives it on Linux and macOS
            log = log.decode(errors="replace")
        done = set(re.findall(r"^(\S+) +(?:pass|FAIL|update|skip) ", log, re.M))
        running = next((name for name in names if name not in done), "none")
        return subprocess.CompletedProcess(command, 1, f"{log}\n  stopped after {timeout} s, {len(done)} tests done: {running} was running\n")


# Runs each shard in a process of its own, at most jobs at once, and returns one log: each shard's lines, then the
# result lines of every shard in the tests' order, and the total.
# A process's cache folder (--cache-dir) is a subfolder of its own: on Windows a file one process reads cannot be
# replaced by another's write, which logs a warning.
def run_shards(command, env, shards, jobs, timeout):
    def run(index, shard):
        own = list(command)
        if "--cache-dir" in own:
            at = own.index("--cache-dir") + 1
            own[at] = str(Path(own[at]) / f"shard-{index}")
        return run_tests(own + ["--scenes", ",".join(shard)], env, shard, timeout)
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        results = list(pool.map(run, range(len(shards)), shards))
    logs = [result.stdout for result in results]
    rows = []
    notes = []
    passed = total = skipped = 0
    for shard, result in zip(shards, results):
        rows += [line for line in result.stdout.splitlines() if re.match(r"^\S+ +(pass|FAIL|update|skip) ", line)]
        found = re.findall(r"^(\d+) of (\d+) tests passed", result.stdout, re.M)
        for done, count in found:
            passed += int(done)
            total += int(count)
        skipped += sum(int(n) for n in re.findall(r"^skipped: (\d+) tests", result.stdout, re.M))
        # A process that stopped before its total counts its tests as failed.
        if not found:
            total += len(shard)
            notes.append(f"  a process of {len(shard)} tests ({shard[0]}, ...) stopped with exit code {result.returncode}")
    names = [name for shard in shards for name in shard]
    rows.sort(key=lambda line: names.index(line.split()[0]) if line.split()[0] in names else len(names))
    code = max((result.returncode for result in results), key=abs)
    summary = ["test           result  differing max diff  seconds", *rows, *notes]
    if skipped:
        summary.append(f"skipped: {skipped} tests that need parts of the renderer this backend does not run yet (development plan, phase 6).")
    summary.append(f"{passed} of {total} tests passed in {len(shards)} processes.")
    return code, "\n".join(logs + summary) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--lavapipe", action="store_true", help="download (once) and run a third-party Mesa build, lavapipe, pinned by SHA-256; on Linux: run the system's own")
    parser.add_argument("--preset", default={"darwin": "macOS-release", "linux": "linux-release"}.get(sys.platform, "x64-release"),
                        help="the build preset whose rasm_image_tests runs (default x64-release, macOS-release on macOS, linux-release on Linux)")
    parser.add_argument("--build", action="store_true", help="build rasm_image_tests first")
    parser.add_argument("--update", action="store_true", help="write the rendered images as the new goldens")
    parser.add_argument("--scenes", help="only these tests, comma-separated (rasm_image_tests --list names them)")
    parser.add_argument("--suite", choices=["all", "pr"], default="all",
                        help="all (the default) or pr: one or two tests per feature, as CI runs on pull requests (PR_SUITE)")
    parser.add_argument("--fetch-only", action="store_true", help="fetch lavapipe and Sponza, print the driver's manifest path, run nothing")
    parser.add_argument("--backend", choices=["vulkan", "d3d12", "metal", "webgpu"], default="vulkan",
                        help="the backend the tests render with, compared with the same goldens (default vulkan; d3d12 needs a build with -DRASM_D3D12=ON)")
    parser.add_argument("--dawn", choices=["d3d12", "vulkan", "metal"],
                        help="with --backend webgpu: Dawn's backend underneath (default d3d12, metal on macOS; vulkan with --lavapipe)")
    parser.add_argument("--warp", action="store_true",
                        help="with --backend d3d12: download (once) and run WARP from the Microsoft.Direct3D.WARP NuGet package, pinned by SHA-256")
    parser.add_argument("--jobs", type=int, default=1,
                        help="run the tests in this many processes at once, each a share of them (default 1); a test stays with the tests it is compared with")
    parser.add_argument("--shard", metavar="K/N",
                        help="run only the K-th of N shares of the tests (1 <= K <= N), so N machines split one run; each share runs in --jobs processes")
    parser.add_argument("--timeout", type=int, metavar="SECONDS",
                        help="stop a process of tests after this long and fail, naming the test it was in (default: no limit)")
    args = parser.parse_args()
    shard = re.fullmatch(r"(\d+)/(\d+)", args.shard or "1/1")
    if not shard or not 1 <= int(shard[1]) <= int(shard[2]) or args.jobs < 1:
        sys.exit("--shard is K/N with 1 <= K <= N, and --jobs at least 1.")
    shard_index, shard_count = int(shard[1]) - 1, int(shard[2])

    vulkan = args.backend == "vulkan"
    webgpu = args.backend == "webgpu"
    if args.dawn and not webgpu:
        sys.exit("--dawn is for --backend webgpu.")
    if webgpu and args.lavapipe and args.dawn in ("d3d12", "metal"):
        sys.exit("--lavapipe is a Vulkan driver: Dawn runs on it with --dawn vulkan.")
    if args.lavapipe and not (vulkan or webgpu):
        sys.exit("--lavapipe is for --backend vulkan or webgpu.")
    if vulkan and not args.lavapipe:
        sys.exit("The goldens are lavapipe's, so the Vulkan tests run only on it. Pass --lavapipe: it downloads (once) and runs a "
                 f"third-party Mesa build (mesa-dist-win {MESA_VERSION}, lavapipe, SHA-256 pinned).")
    if args.warp and args.backend != "d3d12":
        sys.exit("--warp is for --backend d3d12.")
    if args.update and not vulkan:
        sys.exit("The goldens are lavapipe's: --update runs on --lavapipe, with the Vulkan backend.")
    if args.update and sys.platform.startswith("linux"):
        sys.exit("The goldens come from mesa-dist-win's lavapipe: --update runs on Windows. This system's Mesa draws other pixels.")

    if args.fetch_only:
        if args.warp:
            print(fetch_warp())
            return 0
        fetch_sponza()
        print(fetch_lavapipe())
        return 0

    if args.build:
        subprocess.run(["cmake", "--build", "--preset", args.preset, "--target", "rasm_image_tests"], cwd=ROOT, check=True)
    exe = ROOT / "build" / args.preset / "tests" / ("rasm_image_tests.exe" if os.name == "nt" else "rasm_image_tests")
    if not exe.exists():
        sys.exit(f"{exe} is not built: run with --build, or cmake --build --preset {args.preset} --target rasm_image_tests.")

    if args.suite == "pr" and args.scenes:
        sys.exit("--suite pr is a list of tests itself: leave out --scenes.")
    if args.suite == "pr":
        args.scenes = ",".join(PR_SUITE)
    scenes = ",".join(name.strip() for name in args.scenes.split(",") if name.strip()) if args.scenes else ""
    selected = set(scenes.split(",")) if scenes else None
    command = [str(exe)]
    env = dict(os.environ)
    env.pop("RASM_D3D12_WARP", None)
    env.pop("RASM_WEBGPU_BACKEND", None)
    # Sponza is fetched for any backend, for every test that draws it (sponza, mesh_sponza, ...).
    if not selected or any("sponza" in name for name in selected):
        command += ["--sponza", str(fetch_sponza())]
    if args.lavapipe:
        icd = fetch_lavapipe()
        env.update(VK_DRIVER_FILES=str(icd), **LAVAPIPE_ENV)
        env.pop("VK_ICD_FILENAMES", None)
    if webgpu:
        env["RASM_WEBGPU_BACKEND"] = args.dawn or ("vulkan" if args.lavapipe else "metal" if sys.platform == "darwin" else "d3d12")
    warp = fetch_warp() if args.warp else None
    if warp:
        env["RASM_D3D12_WARP"] = str(warp)
    # DXC is slow (minutes for the renderer's shaders on CI's four threads), so D3D12 reads them from a DXIL pack: example
    # 34's, which the build cooks (RASM_EXAMPLE_DXIL_PACK), or the one tools/dxil_check.py made. A shader the pack lacks (an
    # example's own) is compiled. A pack's key leaves out the compiler, so a pack older than the shaders or this build's
    # rasm-cook (a new Slang or DXC) is not used.
    # WebGPU reads example 34's WGSL pack the same way, where the build cooked one (RASM_WEBGPU).
    if args.backend in ("d3d12", "webgpu"):
        cook = ROOT / "build" / args.preset / "tools" / "cook" / ("rasm-cook.exe" if os.name == "nt" else "rasm-cook")
        # --build builds no rasm-cook, so the files that make a pack's code count too.
        compiler = [ROOT / "src" / "renderer" / name for name in ("shaderCompiler.cpp", "slangCompiler.cpp", "wgslPrune.cpp")]
        sources = [f for f in [cook, *compiler, *(ROOT / "shaders").rglob("*")] if f.is_file()]
        name = "wgsl" if webgpu else "dxil"
        packs = [ROOT / "build" / args.preset / "examples" / "cooked" / f"shaders.{name}.rpak"] + ([] if webgpu else [DXIL_PACK])
        fresh = [pack for pack in packs if pack.exists() and all(f.stat().st_mtime <= pack.stat().st_mtime for f in sources)]
        if fresh:
            command += ["--shader-pack", str(fresh[0])]
            print(f"shaders from {fresh[0].relative_to(ROOT)}")
        else:
            print(f"no {name.upper()} pack newer than shaders/, the shader compiler's sources and rasm-cook ({', '.join(str(p.relative_to(ROOT)) for p in packs)}): every shader is compiled")
    # Dawn compiles each pipeline's WGSL when it is made (P46): WebGPU runs get a cache folder, where Dawn's blob cache keeps
    # what Tint and the backend's compiler made (a folder per adapter) for the next pipeline and the next run.
    if webgpu:
        command += ["--cache-dir", str(ROOT / "build" / args.preset / "image-test-cache")]
    if args.update:
        command.append("--update")
    command += ["--backend", args.backend]

    start = time.monotonic()
    # Every machine of a --shard run deals all of them, shard_count * jobs, and takes its own jobs of them in snake order
    # (machine 1 of 4 takes shares 1, 8, 9, ...), so the costliest share runs beside the cheapest and every machine's
    # processes cost about the same in all.
    sharded = args.jobs > 1 or shard_count > 1
    shards = []
    if sharded:
        seconds = TEST_SECONDS.get("webgpu-lavapipe" if webgpu and args.lavapipe else "d3d12-warp" if args.warp else "", {})
        shards = make_shards(exe, selected, shard_count * args.jobs, seconds)
        if not any(shards):
            sys.exit(f"No test is named {scenes} (rasm_image_tests --list names them).")
        shards = [shards[r * shard_count + (shard_index if r % 2 == 0 else shard_count - 1 - shard_index)] for r in range(args.jobs)]
        shards = [shard for shard in shards if shard]
        if not shards:
            print(f"--shard {args.shard}: no test falls to this share ({shard_count * args.jobs} shares, fewer groups of tests).")
            return 0
        if shard_count > 1:
            print(f"--shard {args.shard}: {sum(len(shard) for shard in shards)} tests in {len(shards)} processes", flush=True)
    if sharded:
        returncode, log = run_shards(command, env, shards, args.jobs, args.timeout)
    else:
        result = run_tests(command + (["--scenes", scenes] if args.scenes else []), env, scenes.split(",") if scenes else [], args.timeout)
        returncode, log = result.returncode, result.stdout
    (ROOT / "build" / args.preset / "image-tests.log").write_text(log, encoding="utf-8")

    devices = sorted(set(re.findall(r"name: (.+?) -- type", log) + re.findall(r"D3D12 adapter: (.+?) \(Agility", log) + re.findall(r"Metal: (.+?), Metal 4", log) +
                         [f"{name} (Dawn on {api})" for name, api in re.findall(r"WebGPU adapter: (.+?) \(Dawn on (\w+)", log)]))
    table = [line for line in log.splitlines() if re.match(r"^(test |\S+ +(pass|FAIL|update|skip) |skipped: |\d+ of \d+ tests|  \S)", line)]
    if sharded:
        # A shard's own table is merged into the last one, but not the lines above it that say what a failed check saw.
        end = log.rindex("test           result")
        table = [line for line in log[:end].splitlines() if re.match(r"^  \S", line)] + log[end:].splitlines()
    messages = [line for line in log.splitlines() if re.match(r"^\[(ERROR|WARNING): (Validation|Performance|General)\]", line) or re.search(r"\] \[(error|warning)\] ", line)]
    # What the backend_present_ tests get on a window without their mode, which presents with FIFO.
    messages = [line for line in messages if not re.search(r"The window has no (MAILBOX|IMMEDIATE) present mode", line)]
    print(f"device: {', '.join(devices) or 'unknown'}")
    if warp or args.lavapipe:
        print(f"CPU: {platform.processor() or 'unknown'}")   # a CPU rasterizer's image can depend on it (C25)
    print("\n".join(table))
    print(f"validation and engine messages: {len(messages)}")
    for line in sorted(set(messages))[:20]:
        print(f"  {line}")
    print(f"full log: build/{args.preset}/image-tests.log ({time.monotonic() - start:.0f} s)")

    if not devices and returncode != 0:
        print("rasm_image_tests stopped before it made a device:")
        print("\n".join(log.splitlines()[-10:]))
        return returncode
    if args.lavapipe and (not devices or any("llvmpipe" not in device for device in devices)):
        print("The tests did not run on lavapipe (llvmpipe): the Vulkan loader did not take VK_DRIVER_FILES. An elevated "
              "process ignores it; run unelevated, or register the driver as CI does (.github/workflows/ci.yml).")
        return 1
    if warp and (not devices or any(str(warp).lower() not in device.lower() for device in devices)):
        print(f"The tests did not run on the WARP of {warp}.")
        return 1
    if messages:
        return 1
    return returncode


if __name__ == "__main__":
    sys.exit(main())
