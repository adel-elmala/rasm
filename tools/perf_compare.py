"""Frame times of two revisions side by side, plus the reference: the check every change to the renderer,
the RHI or the shaders runs (docs/development_plan.md, "Rules for every PR"), so that no change makes Vulkan slower.

    python tools/perf_compare.py [--base main] [--head HEAD] [--reference auto|none|<rev>]
                                 [--examples 05_city,09_gltf_materials,...] [--rounds 12] [--frames 1000] [--warmup 200]
                                 [--out table.md]

Each revision is checked out into build/perf/src/<sha> (a git worktree) and built clean, once, with the x64-release preset
(macOS-release on a Mac; linux-release on Linux, with --reference none: the reference is older than that preset) into build/perf/<sha>: only the examples, with the vcpkg packages shared in build/perf/vcpkg_installed. A folder with a
finished build is used again; one without is made again from nothing. Only committed code is measured.

Then, round after round, each example runs headless on each revision in a rotated order (A B R, B R A, R A B, ...), so
heat and background load fall on each alike. The runs take --stats (examples/exampleArgs.h): no validation, no UI,
1920 x 1080, a fixed time step, every frame's FrameStats after --warmup frames. A run's value is the median of its
frames; a revision's value is the median of its runs, with their spread (IQR, the middle half).

Three times per example: the GPU frame (FrameStats::gpuFrameMs), the CPU work (FrameStats::cpuWorkMs, the frame without
the CPU's waits for the GPU and the swapchain) and the CPU thread (FrameStats::cpuThreadMs, the CPU time the thread that
runs the frames was scheduled for: other processes and the waits the scheduler parks it in add none; measured, it
moves like the CPU work, so it checks it). A revision older than cpuThreadMs (phase 6 PR 2) shows n/a for it. Flags:
- REGRESSION: head slower than base by more than max(1 % of base, base's IQR);
- DRIFT: head slower than the reference by more than max(1 % of the reference, its IQR). The reference is the first
  commit with this script: the v0.1.0 engine plus this harness, with no rendering change. Losses too small to flag one
  change at a time show here once they add up.
The IQR term keeps noise from being flagged. Measured on an RTX 3060 (docs/log/development_plan_2026.md, "Reference
numbers"): the GPU frame of one build varies by about 0.2 % between runs, so 1 % decides; the CPU work, a few tenths of
a millisecond, varies by 5 to 10 %, so for it only a larger loss is seen; the CPU thread's noise is in that log.
The size of a program's environment and of its path can move its CPU times, most likely through where its stack lands
inside a memory page: the same in every run of a build, but not in two builds. It moved 11_many_lights's CPU work by up
to 7 % on an M4 Pro, with no change in the code that runs (P51). So each round runs every arm with another size of an unused
environment variable (stack_padding), and the median is over many places, not one. On a Mac the script also keeps the
machine awake (caffeinate): asleep, it runs only for moments, and the times mean nothing.
The table is printed, and written as Markdown with --out (for the PR body). The exit code is 1 when anything is flagged.
Delete build/perf and run `git worktree prune` to free the space.

    python tools/perf_compare.py --on metal               # on a Mac: the same comparison of revisions, on Metal

--on metal builds the revisions with -DRASM_METAL=ON into build/perf/<sha>-metal and runs them on Metal. The reference is then
the last commit of Metal's bring-up (METAL_REFERENCE), since v0.1.0 has no Metal. Use it on a Mac, where the Vulkan
driver's own time hides much of RASM's.

On a Mac the CPU times say little: macOS moves a program that waits often to the slow efficiency cores, which makes them up
to 6 times larger for the same work (P52). So there the CPU is judged by the instructions it runs per frame, over all of
the program's threads, which one build repeats within 0.1 % on an idle Mac. The CPU times are in the table and never flagged.
The backend_* tests write no frameMs, so they have no instruction count.

    python tools/perf_compare.py --backend d3d12 [--head HEAD] [--examples backend_clear,backend_fullscreen,01_render_graph] [--warp]
    python tools/perf_compare.py --backend d3d12,webgpu [--dawn d3d12,vulkan] [--examples backend_clear,backend_fullscreen]
    python tools/perf_compare.py --backend metal          # on a Mac: Vulkan (KosmicKrisp) and Metal 4
    python tools/perf_compare.py --backend metal,webgpu   # on a Mac: also WebGPU, on Dawn's Metal backend

--backend measures one revision (--head) on Vulkan and on other backends, interleaved the same way, built with those
backends (-DRASM_D3D12=ON, -DRASM_WEBGPU=ON, -DRASM_METAL=ON, and the tests) into build/perf/<sha>-<backends>. Metal runs
D3D12's workloads (its default since phase 6 PR 15: the backend_* tests and examples 01, 02, 04, 05, 09 and 11). WebGPU is measured once
per Dawn backend that --dawn names (RASM_WEBGPU_BACKEND), and runs the backend_* tests and examples 01 and 04 so far (its default). Its workloads are the examples it names, run
with --backend, and the backend_* tests of rasm_image_tests, which render with a RenderContext alone (a clear, and a
full-screen pass) at 1920 x 1080 and write the same frame times (rasm_image_tests --stats). They and the
GPU-driven scenes of examples 01, 02, 04, 05, 09 and 11 are the default (development plan, phase 6, PR 7). Nothing is
flagged: the table shows the gaps, which the PR explains. --warp runs the D3D12 side on WARP (RASM_D3D12_WARP, the NuGet package tools/image_tests.py
fetches), which measures the CPU only. --timers adds a table of every GPU timer (FrameStats::gpuTimers, the passes) of
the examples on both backends (the examples' --stats-timers; median of the runs' medians), to find the passes a gap is in.
"""

import argparse
import ctypes
import json
import os
import statistics
import subprocess
import sys
import threading
import time
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent.parent
PERF = ROOT / "build" / "perf"
SCRIPT = "tools/perf_compare.py"
EXAMPLES = ["05_city", "09_gltf_materials", "11_many_lights", "20_views", "28_point_cloud", "31_oit", "36_animation_player", "39_decals"]
BACKEND_WORKLOADS = ["backend_clear", "backend_fullscreen", "01_render_graph", "02_gltf", "04_compute", "05_city", "09_gltf_materials", "11_many_lights"]
# WebGPU runs the backend_* tests and examples 01 and 04 so far (phase 6, PR 10).
WEBGPU_WORKLOADS = ["backend_clear", "backend_fullscreen", "01_render_graph", "04_compute"]
# Metal runs every example since phase 6 PR 15, the GPU-driven scene by draw slots.
METAL_WORKLOADS = BACKEND_WORKLOADS
PRESET = {"darwin": "macOS-release", "linux": "linux-release"}.get(sys.platform, "x64-release")
METRICS = [("gpuFrameMs", "GPU frame"), ("cpuWorkMs", "CPU work"), ("cpuThreadMs", "CPU thread")]
NOT_FLAGGED = set()
if sys.platform == "darwin":
    METRICS.append(("cpuInstructions", "CPU, million instructions"))
    NOT_FLAGGED = {"cpuWorkMs", "cpuThreadMs"}
OPTIONAL_METRICS = {"cpuThreadMs"}  # not in a revision older than phase 6 PR 2
LIMIT_PERCENT = 1.0
METAL_REFERENCE = "27ef19a1f91c"  # phase 6 PR 17, the last of Metal's bring-up
PAGE_BYTES = 16384  # the largest page of the machines measured (Apple silicon); a multiple of the others' 4096


def git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, check=True, capture_output=True, text=True).stdout.strip()


def resolve(rev):
    return git("rev-parse", "--verify", rev + "^{commit}")


# The first commit in head's history that added this script.
def find_reference(head):
    commits = git("log", "--diff-filter=A", "--format=%H", head, "--", SCRIPT).splitlines()
    return commits[-1] if commits else None


# A backend build (--backend) has a folder of its own: it is made with that backend and the tests.
def build_folder(sha, backend=None):
    return PERF / (sha[:12] + (f"-{backend}" if backend else ""))


# A workload named backend_* is that test of rasm_image_tests; any other is an example.
def executable(sha, example, backend=None):
    suffix = ".exe" if sys.platform == "win32" else ""
    if example.startswith("backend_"):
        return build_folder(sha, backend) / "tests" / ("rasm_image_tests" + suffix)
    return build_folder(sha, backend) / "examples" / (example + suffix)


def build(sha, examples, backend=None):
    # The examples read their shaders and assets from the worktree, so it must exist even for a finished build.
    src = PERF / "src" / sha[:12]
    if not src.exists():
        git("worktree", "prune")
        git("worktree", "add", "--detach", str(src), sha)
    out = build_folder(sha, backend)
    done = out / "perf-build.done"
    if done.exists() and all(executable(sha, e, backend).exists() for e in examples):
        return
    if out.exists() and not done.exists():
        subprocess.run(["cmake", "-E", "rm", "-rf", str(out)], check=True)
    print(f"building {sha[:12]} into {out} ...", flush=True)
    options = ["-DRASM_BUILD_TESTS=ON", *(f"-DRASM_{name.upper()}=ON" for name in backend.split("-"))] if backend else ["-DRASM_BUILD_TESTS=OFF"]
    configure = ["cmake", "--preset", PRESET, "-B", str(out), *options, "-DRASM_INSTALL=OFF",
                 f"-DVCPKG_INSTALLED_DIR={PERF / 'vcpkg_installed'}"]
    targets = sorted({"rasm_image_tests" if e.startswith("backend_") else e for e in examples})
    for command in (configure, ["cmake", "--build", str(out), "--target", *targets]):
        proc = subprocess.run(command, cwd=src, capture_output=True, text=True, errors="replace")
        if proc.returncode != 0:
            sys.exit(f"{' '.join(command)} failed:\n{proc.stdout[-4000:]}\n{proc.stderr[-4000:]}")
    done.write_text(sha + "\n")


# The environment with a variable no program reads, whose size moves the stack: another place in the page each round
# (steps of the golden ratio, which spread evenly for any number of rounds), the same for every arm of a round.
def stack_padding(round_index, env=None):
    size = int(round_index * 0.6180339887 % 1.0 * PAGE_BYTES)
    return {**(os.environ if env is None else env), "RASM_PERF_PADDING": "x" * size}


# Keeps a Mac awake until this script ends. -s holds only on AC power; -i also stops the idle sleep on a battery.
def keep_awake():
    if sys.platform == "darwin":
        subprocess.Popen(["caffeinate", "-s", "-i", "-w", str(os.getpid())])


# The instructions a process has run on a Mac, on either kind of core (rusage_info_v6's ri_instructions, word 31).
def instructions(pid):
    info = (ctypes.c_uint64 * 64)()
    return info[31] if ctypes.CDLL("/usr/lib/libproc.dylib").proc_pid_rusage(pid, 6, ctypes.byref(info)) == 0 else None


# Runs a command like subprocess.run, and on a Mac also gives its instruction count over the run: (time, count) samples.
def run_watched(command, cwd, env, timeout):
    proc = subprocess.Popen(command, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace")
    samples = []
    ended = threading.Event()

    def watch():
        while not ended.wait(0.02):
            count = instructions(proc.pid)
            if count is not None:
                samples.append((time.time(), count))

    watcher = threading.Thread(target=watch)
    if sys.platform == "darwin":
        watcher.start()
    try:
        stdout, stderr = proc.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        proc.kill()
        stdout, _ = proc.communicate()
        raise subprocess.TimeoutExpired(command, timeout, output=stdout)
    finally:
        ended.set()
        if watcher.is_alive():
            watcher.join()
    return subprocess.CompletedProcess(command, proc.returncode, stdout, stderr), samples


# The instructions per frame, in millions, over the measured frames from 5 to 85 % of them. frame_ms: each measured frame's
# frameMs. end: when the stats were written, just after the last frame and its image, which the last 15 % leave out.
def instructions_per_frame(samples, frame_ms, end):
    first, last = len(frame_ms) // 20, len(frame_ms) * 17 // 20
    window_end = end - sum(frame_ms[last:]) / 1000.0
    window_start = window_end - sum(frame_ms[first:last]) / 1000.0
    before = [sample for sample in samples if sample[0] <= window_start]
    inside = [sample for sample in samples if window_start < sample[0] <= window_end]
    if not before or not inside:
        return None
    # The samples nearest the window's ends, as the rate between them times the window's mean frame.
    rate = (inside[-1][1] - before[-1][1]) / (inside[-1][0] - before[-1][0])
    return rate * (window_end - window_start) / (last - first) / 1e6


# backend: the --backend the workload runs with (None: Vulkan, which a Mac's examples would not pick by themselves).
def run(sha, example, args, backend=None, build_backend=None, env=None):
    exe = executable(sha, example, build_backend)
    runs = PERF / "runs"
    runs.mkdir(parents=True, exist_ok=True)
    stats = runs / f"{example}.json"
    stats.unlink(missing_ok=True)
    if example.startswith("backend_"):
        command = [str(exe), "--scenes", example, "--frames", str(args.frames), "--stats", str(stats), "--stats-warmup", str(args.warmup)]
    else:
        command = [str(exe), "--headless", "--fixed-step", "--wait-for-loads", "--frames", str(args.frames), "--out", str(runs / f"{example}.png"),
                   "--stats", str(stats), "--stats-warmup", str(args.warmup)]
    if backend or not example.startswith("backend_"):
        command += ["--backend", backend or "vulkan"]
    if args.timers and not example.startswith("backend_"):
        command += ["--stats-timers"]
    try:
        proc, samples = run_watched(command, exe.parent, env, 900)
    except subprocess.TimeoutExpired as e:
        output = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        sys.exit(f"{example} ({sha[:12]}) did not end within 900 s; its last output:\n{output[-3000:]}")
    if proc.returncode == 0 and not stats.exists():
        sys.exit(f"{example} ({sha[:12]}) wrote no stats: that revision is older than the examples' --stats (phase 6 PR 1), so it cannot be measured")
    if proc.returncode != 0:
        sys.exit(f"{example} ({sha[:12]}) failed with exit code {proc.returncode}:\n{proc.stdout[-3000:]}\n{proc.stderr[-3000:]}")
    frames = json.loads(stats.read_text(encoding="utf-8"))
    optional = {*OPTIONAL_METRICS, "cpuInstructions", "frameMs"}
    if backend == "webgpu" and sys.platform == "darwin":
        optional.add("gpuFrameMs")  # no GPU timers there (D82)
    missing = [key for key, _ in METRICS if not frames.get(key) and key not in optional]
    if missing:
        sys.exit(f"{example} ({sha[:12]}) wrote no {', '.join(missing)} values")
    values = {key: statistics.median(frames[key]) for key, _ in METRICS if frames.get(key)}
    frame_times = frames.get("frameMs") or frames.get("cpuFrameMs")  # cpuFrameMs: a build from before 0.3
    if frame_times:
        values["frameMs"] = statistics.mean(frame_times)
    for name, times in frames.get("timers", {}).items():
        values["timer:" + name] = statistics.median(times)
    if samples and frame_times:
        count = instructions_per_frame(samples, frame_times, stats.stat().st_mtime)
        if count is not None:
            values["cpuInstructions"] = count
    return values


def summary(values):
    if not values:
        return None, None
    if len(values) < 2:
        return values[0], 0.0
    q1, _, q3 = statistics.quantiles(values, n=4)
    return statistics.median(values), q3 - q1


def percent(value, against):
    return 100.0 * (value - against) / against if against > 0 else 0.0


def cell(value, iqr):
    return "n/a" if value is None else f"{value:.3f} ({iqr:.3f})"


def change(value, against):
    return "n/a" if value is None or against is None else f"{percent(value, against):+.1f} %"


# --timers: each GPU timer of each example on every arm, in the order the frame recorded them.
def timers_table(arms, examples, results):
    others = [name for name, _, _ in arms[1:]]
    header = "| Workload | GPU timer | Vulkan | " + " | ".join(f"{label(name)} | {label(name)} / Vulkan" for name in others) + " |"
    lines = [header, "|" + "---|" * (header.count("|") - 1)]
    for example in examples:
        keys = []
        for name, _, _ in arms:
            keys += [key for key in results[(name, example)] if key.startswith("timer:") and key not in keys]
        for key in keys:
            vulkan, _ = summary(results[("vulkan", example)].get(key, []))
            cells = ["n/a" if vulkan is None else f"{vulkan:.3f}"]
            for name in others:
                other, _ = summary(results[(name, example)].get(key, []))
                ratio = "n/a" if vulkan is None or other is None or vulkan <= 0 else f"{other / vulkan:.2f}"
                cells += ["n/a" if other is None else f"{other:.3f}", ratio]
            lines.append(f"| {example} | {key[len('timer:'):]} | " + " | ".join(cells) + " |")
    return "GPU timers (the passes), milliseconds, median of the runs.\n\n" + "\n".join(lines) + "\n"


# An arm's column title: D3D12, Metal, or WebGPU (Dawn on D3D12).
def label(name):
    if name.startswith("webgpu-"):
        return f"WebGPU (Dawn on {name[len('webgpu-'):].replace('d3d12', 'D3D12').replace('vulkan', 'Vulkan').replace('metal', 'Metal')})"
    return "Metal" if name == "metal" else name.upper()


# --backend: the head on Vulkan and on the other backends, interleaved; the table shows each one's change against
# Vulkan. WebGPU is an arm per Dawn backend (--dawn), picked by RASM_WEBGPU_BACKEND.
def compare_backends(args):
    head = resolve(args.head)
    backends = [b for b in args.backend.split(",") if b]
    default_workloads = METAL_WORKLOADS if "metal" in backends else BACKEND_WORKLOADS if "d3d12" in backends and "webgpu" not in backends else WEBGPU_WORKLOADS
    examples = [e for e in (args.examples or ",".join(default_workloads)).split(",") if e]
    metrics = METRICS
    if "webgpu" in backends and sys.platform == "darwin":
        # WebGPU has no GPU timers on a Mac (D82): the mean frame time compares the backends there, as these scenes are
        # bound by the GPU. The backend_* tests write none.
        metrics = METRICS + [("frameMs", "Frame, mean")]
        examples = [e for e in examples if not e.startswith("backend_")]
        print("note: no backend_* workloads: they write GPU times only, which WebGPU has none of on a Mac.")
        if not examples:
            sys.exit("Nothing is left to measure: name examples with --examples.")
    if git("status", "--porcelain", "--untracked-files=no"):
        print("note: the working tree has changes; only committed code is measured.")
    print(f"head       {head[:12]}  {git('log', '-1', '--format=%s', head)}")
    build_backend = "-".join(sorted(backends))
    build(head, examples, build_backend)
    env = dict(os.environ)
    env.pop("RASM_D3D12_WARP", None)
    env.pop("RASM_WEBGPU_BACKEND", None)
    arms = [("vulkan", env, "vulkan")]
    if "d3d12" in backends:
        d3d12_env = dict(env)
        if args.warp:
            sys.path.insert(0, str(ROOT / "tools"))
            import image_tests
            d3d12_env["RASM_D3D12_WARP"] = str(image_tests.fetch_warp())
        arms.append(("d3d12", d3d12_env, "d3d12"))
    if "metal" in backends:
        arms.append(("metal", env, "metal"))
    if "webgpu" in backends:
        for dawn in [d for d in args.dawn.split(",") if d]:
            arms.append((f"webgpu-{dawn}", {**env, "RASM_WEBGPU_BACKEND": dawn}, "webgpu"))
    results = {(name, example): {key: [] for key, _ in metrics} for name, _, _ in arms for example in examples}
    for round_index in range(args.rounds):
        shift = round_index % len(arms)
        order = arms[shift:] + arms[:shift]
        print(f"round {round_index + 1}/{args.rounds}: {' '.join(name for name, _, _ in order)}", flush=True)
        for example in examples:
            for name, arm_env, backend in order:
                for key, value in run(head, example, args, backend, build_backend, stack_padding(round_index, arm_env)).items():
                    results[(name, example)].setdefault(key, []).append(value)

    others = arms[1:]
    header = "| Workload | Time | Vulkan (IQR) | " + " | ".join(f"{label(name)} (IQR) | {label(name)} vs Vulkan" for name, _, _ in others) + " |"
    lines = [header, "|" + "---|" * (header.count("|") - 1)]
    for example in examples:
        for key, metric in metrics:
            vulkan, vulkan_iqr = summary(results[("vulkan", example)][key])
            cells = [cell(vulkan, vulkan_iqr)]
            for name, _, _ in others:
                other, other_iqr = summary(results[(name, example)][key])
                cells += [cell(other, other_iqr), change(other, vulkan)]
            lines.append(f"| {example} | {metric} | " + " | ".join(cells) + " |")
    device = "D3D12 on WARP, the others on the GPU" if args.warp else "all on the GPU"
    caption = (f"Milliseconds{' (instructions: millions)' if sys.platform == 'darwin' else ''}, median of {args.rounds} runs (median of frames {args.warmup}..{args.frames} each), Release, "
               f"headless 1920 x 1080, {device}. Head {head[:12]}.")
    table = caption + "\n\n" + "\n".join(lines) + "\n"
    if args.timers:
        table += "\n" + timers_table(arms, examples, results)
    print("\n" + table)
    if args.out:
        Path(args.out).write_text(table, encoding="utf-8")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", default="main")
    parser.add_argument("--head", default="HEAD")
    parser.add_argument("--reference", default="auto", help="auto: the first commit with this script (with --on metal, the end of Metal's bring-up); none: leave it out")
    parser.add_argument("--examples", help=f"the workloads (default: {','.join(EXAMPLES)}; with --backend, {','.join(BACKEND_WORKLOADS)})")
    parser.add_argument("--rounds", type=int, default=12)
    parser.add_argument("--frames", type=int, default=1000)
    parser.add_argument("--warmup", type=int, default=200)
    parser.add_argument("--out", help="also write the table as Markdown to this file")
    parser.add_argument("--backend", help="d3d12, webgpu, metal or a list of them (d3d12,webgpu): compare the head on Vulkan and on these backends instead of revisions")
    parser.add_argument("--on", choices=["metal"], help="compare the revisions on this backend instead of Vulkan (a Mac)")
    parser.add_argument("--dawn", default="metal" if sys.platform == "darwin" else "d3d12,vulkan",
                        help="with --backend webgpu: Dawn's backends, an arm each (default d3d12,vulkan; metal on macOS)")
    parser.add_argument("--warp", action="store_true", help="with --backend d3d12: run D3D12 on WARP")
    parser.add_argument("--timers", action="store_true", help="with --backend: also a table of the examples' GPU timers")
    args = parser.parse_args()
    if args.warmup >= args.frames:
        sys.exit("--warmup must be less than --frames")
    if args.rounds < 1:
        sys.exit("--rounds must be 1 or more")
    if args.backend and not set(args.backend.split(",")) <= {"d3d12", "webgpu", "metal"}:
        sys.exit("--backend takes d3d12, webgpu, metal or a list of them (d3d12,webgpu)")
    if args.warp and "d3d12" not in (args.backend or ""):
        sys.exit("--warp is for --backend d3d12")
    if not set(args.dawn.split(",")) <= {"d3d12", "vulkan", "metal"}:
        sys.exit("--dawn takes d3d12, vulkan or both, or metal on macOS")
    if args.on and args.backend:
        sys.exit("--on compares revisions on one backend, --backend compares backends: take one")
    if args.on and sys.platform != "darwin":
        sys.exit("--on metal needs a Mac")
    if args.timers and not args.backend:
        sys.exit("--timers is for --backend")
    keep_awake()
    if args.backend:
        return compare_backends(args)
    args.examples = args.examples or ",".join(EXAMPLES)

    examples = [e for e in args.examples.split(",") if e]
    arms = [("base", resolve(args.base)), ("head", resolve(args.head))]
    if args.reference != "none":
        reference = resolve(args.reference) if args.reference != "auto" else resolve(METAL_REFERENCE) if args.on else find_reference(arms[1][1])
        if reference is None:
            sys.exit(f"no commit in {args.head}'s history adds {SCRIPT}; pass --reference <rev> or none")
        arms.append(("reference", reference))
    if git("status", "--porcelain", "--untracked-files=no"):
        print("note: the working tree has changes; only committed code is measured.")
    for name, sha in arms:
        print(f"{name:<10} {sha[:12]}  {git('log', '-1', '--format=%s', sha)}")

    for sha in sorted({sha for _, sha in arms}):
        build(sha, examples, args.on)

    results = {(name, example): {key: [] for key, _ in METRICS} for name, _ in arms for example in examples}
    for round_index in range(args.rounds):
        order = arms[round_index % len(arms):] + arms[:round_index % len(arms)]
        print(f"round {round_index + 1}/{args.rounds}: {' '.join(name for name, _ in order)}", flush=True)
        for example in examples:
            for name, sha in order:
                for key, value in run(sha, example, args, args.on, args.on, stack_padding(round_index)).items():
                    results[(name, example)].setdefault(key, []).append(value)

    has_reference = len(arms) == 3
    header = "| Example | Time | base (IQR) | head (IQR) | head vs base |" + (" reference | head vs reference |" if has_reference else "") + " |"
    lines = [header, "|" + "---|" * (header.count("|") - 1)]
    flagged = 0
    for example in examples:
        for key, label in METRICS:
            base, base_iqr = summary(results[("base", example)][key])
            head, head_iqr = summary(results[("head", example)][key])
            flags = []
            if key not in NOT_FLAGGED and base is not None and head is not None and head - base > max(base * LIMIT_PERCENT / 100.0, base_iqr):
                flags.append("REGRESSION")
            row = f"| {example} | {label} | {cell(base, base_iqr)} | {cell(head, head_iqr)} | {change(head, base)} |"
            if has_reference:
                ref, ref_iqr = summary(results[("reference", example)][key])
                if key not in NOT_FLAGGED and ref is not None and head is not None and head - ref > max(ref * LIMIT_PERCENT / 100.0, ref_iqr):
                    flags.append("DRIFT")
                row += f" {cell(ref, ref_iqr)} | {change(head, ref)} |"
            flagged += len(flags)
            lines.append(row + f" {' '.join(flags)} |")
    caption = (f"Milliseconds{' (instructions: millions)' if sys.platform == 'darwin' else ''}, median of {args.rounds} runs (median of frames {args.warmup}..{args.frames} each), "
               f"Release, headless 1920 x 1080{', Metal' if args.on else ''}. " + " ".join(f"{name} {sha[:12]}" for name, sha in arms) + ".")
    table = caption + "\n\n" + "\n".join(lines) + "\n"
    print("\n" + table)
    if args.out:
        Path(args.out).write_text(table, encoding="utf-8")
    print(f"{flagged} flagged." if flagged else "Nothing flagged.")
    return 1 if flagged else 0


if __name__ == "__main__":
    sys.exit(main())
