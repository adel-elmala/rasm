"""Frame times of two revisions side by side, plus the reference: the check every Phase 6 change runs
(docs/development_plan.md, Phase 6), so that no change makes Vulkan slower.

    python tools/perf_compare.py [--base main] [--head HEAD] [--reference auto|none|<rev>]
                                 [--examples 05_city,09_gltf_materials,...] [--rounds 12] [--frames 1000] [--warmup 200]
                                 [--out table.md]

Each revision is checked out into build/perf/src/<sha> (a git worktree) and built clean, once, with the x64-release preset
into build/perf/<sha>: only the examples, with the vcpkg packages shared in build/perf/vcpkg_installed. A folder with a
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
The IQR term keeps noise from being flagged. Measured on an RTX 3060 (docs/development_plan.md, phase 6, "Reference
numbers"): the GPU frame of one build varies by about 0.2 % between runs, so 1 % decides; the CPU work, a few tenths of
a millisecond, varies by 5 to 10 %, so for it only a larger loss is seen; the CPU thread's noise is in the plan.
The table is printed, and written as Markdown with --out (for the PR body). The exit code is 1 when anything is flagged.
Delete build/perf and run `git worktree prune` to free the space.
"""

import argparse
import json
import statistics
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent.parent
PERF = ROOT / "build" / "perf"
SCRIPT = "tools/perf_compare.py"
EXAMPLES = ["05_city", "09_gltf_materials", "11_many_lights", "20_views", "28_point_cloud", "31_oit", "36_animation_player", "39_decals"]
METRICS = [("gpuFrameMs", "GPU frame"), ("cpuWorkMs", "CPU work"), ("cpuThreadMs", "CPU thread")]
OPTIONAL_METRICS = {"cpuThreadMs"}  # older than phase 6 PR 2
LIMIT_PERCENT = 1.0


def git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, check=True, capture_output=True, text=True).stdout.strip()


def resolve(rev):
    return git("rev-parse", "--verify", rev + "^{commit}")


# The first commit in head's history that added this script.
def find_reference(head):
    commits = git("log", "--diff-filter=A", "--format=%H", head, "--", SCRIPT).splitlines()
    return commits[-1] if commits else None


def executable(sha, example):
    return PERF / sha[:12] / "examples" / (example + (".exe" if sys.platform == "win32" else ""))


def build(sha, examples):
    # The examples read their shaders and assets from the worktree, so it must exist even for a finished build.
    src = PERF / "src" / sha[:12]
    if not src.exists():
        git("worktree", "prune")
        git("worktree", "add", "--detach", str(src), sha)
    out = PERF / sha[:12]
    done = out / "perf-build.done"
    if done.exists() and all(executable(sha, e).exists() for e in examples):
        return
    if out.exists() and not done.exists():
        subprocess.run(["cmake", "-E", "rm", "-rf", str(out)], check=True)
    print(f"building {sha[:12]} into {out} ...", flush=True)
    configure = ["cmake", "--preset", "x64-release", "-B", str(out), "-DRASM_BUILD_TESTS=OFF", "-DRASM_INSTALL=OFF",
                 f"-DVCPKG_INSTALLED_DIR={PERF / 'vcpkg_installed'}"]
    for command in (configure, ["cmake", "--build", str(out), "--target", *examples]):
        proc = subprocess.run(command, cwd=src, capture_output=True, text=True, errors="replace")
        if proc.returncode != 0:
            sys.exit(f"{' '.join(command)} failed:\n{proc.stdout[-4000:]}\n{proc.stderr[-4000:]}")
    done.write_text(sha + "\n")


def run(sha, example, args):
    exe = executable(sha, example)
    runs = PERF / "runs"
    runs.mkdir(parents=True, exist_ok=True)
    stats = runs / f"{example}.json"
    stats.unlink(missing_ok=True)
    command = [str(exe), "--headless", "--fixed-step", "--wait-for-loads", "--frames", str(args.frames), "--out", str(runs / f"{example}.png"),
               "--stats", str(stats), "--stats-warmup", str(args.warmup)]
    try:
        proc = subprocess.run(command, cwd=exe.parent, capture_output=True, text=True, errors="replace", timeout=900)
    except subprocess.TimeoutExpired as e:
        output = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        sys.exit(f"{example} ({sha[:12]}) did not end within 900 s; its last output:\n{output[-3000:]}")
    if proc.returncode == 0 and not stats.exists():
        sys.exit(f"{example} ({sha[:12]}) wrote no stats: that revision is older than the examples' --stats (phase 6 PR 1), so it cannot be measured")
    if proc.returncode != 0:
        sys.exit(f"{example} ({sha[:12]}) failed with exit code {proc.returncode}:\n{proc.stdout[-3000:]}\n{proc.stderr[-3000:]}")
    frames = json.loads(stats.read_text(encoding="utf-8"))
    missing = [key for key, _ in METRICS if not frames.get(key) and key not in OPTIONAL_METRICS]
    if missing:
        sys.exit(f"{example} ({sha[:12]}) wrote no {', '.join(missing)} values")
    return {key: statistics.median(frames[key]) for key, _ in METRICS if frames.get(key)}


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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", default="main")
    parser.add_argument("--head", default="HEAD")
    parser.add_argument("--reference", default="auto", help="auto: the first commit with this script; none: leave it out")
    parser.add_argument("--examples", default=",".join(EXAMPLES))
    parser.add_argument("--rounds", type=int, default=12)
    parser.add_argument("--frames", type=int, default=1000)
    parser.add_argument("--warmup", type=int, default=200)
    parser.add_argument("--out", help="also write the table as Markdown to this file")
    args = parser.parse_args()
    if args.warmup >= args.frames:
        sys.exit("--warmup must be less than --frames")
    if args.rounds < 1:
        sys.exit("--rounds must be 1 or more")

    examples = [e for e in args.examples.split(",") if e]
    arms = [("base", resolve(args.base)), ("head", resolve(args.head))]
    if args.reference != "none":
        reference = find_reference(arms[1][1]) if args.reference == "auto" else resolve(args.reference)
        if reference is None:
            sys.exit(f"no commit in {args.head}'s history adds {SCRIPT}; pass --reference <rev> or none")
        arms.append(("reference", reference))
    if git("status", "--porcelain", "--untracked-files=no"):
        print("note: the working tree has changes; only committed code is measured.")
    for name, sha in arms:
        print(f"{name:<10} {sha[:12]}  {git('log', '-1', '--format=%s', sha)}")

    for sha in sorted({sha for _, sha in arms}):
        build(sha, examples)

    results = {(name, example): {key: [] for key, _ in METRICS} for name, _ in arms for example in examples}
    for round_index in range(args.rounds):
        order = arms[round_index % len(arms):] + arms[:round_index % len(arms)]
        print(f"round {round_index + 1}/{args.rounds}: {' '.join(name for name, _ in order)}", flush=True)
        for example in examples:
            for name, sha in order:
                for key, value in run(sha, example, args).items():
                    results[(name, example)][key].append(value)

    has_reference = len(arms) == 3
    header = "| Example | Time | base (IQR) | head (IQR) | head vs base |" + (" reference | head vs reference |" if has_reference else "") + " |"
    lines = [header, "|" + "---|" * (header.count("|") - 1)]
    flagged = 0
    for example in examples:
        for key, label in METRICS:
            base, base_iqr = summary(results[("base", example)][key])
            head, head_iqr = summary(results[("head", example)][key])
            flags = []
            if base is not None and head is not None and head - base > max(base * LIMIT_PERCENT / 100.0, base_iqr):
                flags.append("REGRESSION")
            row = f"| {example} | {label} | {cell(base, base_iqr)} | {cell(head, head_iqr)} | {change(head, base)} |"
            if has_reference:
                ref, ref_iqr = summary(results[("reference", example)][key])
                if ref is not None and head is not None and head - ref > max(ref * LIMIT_PERCENT / 100.0, ref_iqr):
                    flags.append("DRIFT")
                row += f" {cell(ref, ref_iqr)} | {change(head, ref)} |"
            flagged += len(flags)
            lines.append(row + f" {' '.join(flags)} |")
    caption = (f"Milliseconds, median of {args.rounds} runs (median of frames {args.warmup}..{args.frames} each), "
               f"Release, headless 1920 x 1080. " + " ".join(f"{name} {sha[:12]}" for name, sha in arms) + ".")
    table = caption + "\n\n" + "\n".join(lines) + "\n"
    print("\n" + table)
    if args.out:
        Path(args.out).write_text(table, encoding="utf-8")
    print(f"{flagged} flagged." if flagged else "Nothing flagged.")
    return 1 if flagged else 0


if __name__ == "__main__":
    sys.exit(main())
