"""Every shader of the warm-up list compiled to WGSL and checked by Dawn's Tint: the WebGPU spike's measure of how far
the shaders are from WebGPU (development plan, phase 6, PR 9 and 10). Not a must-pass: the shaders that still fail use a
part tier B lacks (64-bit atomics, conservative depth) or wait for the PR of their feature (the plan's PR 10 entry).
With --target msl, the same for Metal (PR 13): MSL, checked by Metal's own compiler through a headless Metal device
(rasm-cook built with -DRASM_METAL=ON, on a Mac with Metal 4); task and mesh shaders are checked too.

    python tools/wgsl_check.py [--target wgsl|msl] [--cook <rasm-cook>] [--shaders shaders] [--jobs N]

It runs rasm-cook shaders --target wgsl in N processes, each with --shard i/N: each shader is compiled by Slang, its
structs are compared with the C++ ones (the scalar layout GpuPtr reads on WGSL), and its WGSL is given to Tint through a headless WebGPU
device on Dawn's Null backend, which needs no GPU (rasm-cook built with -DRASM_WEBGPU=ON). Each shard writes a line per shader to build/<target>/report-<i>.txt; this
script merges them into build/<target>/report.txt and prints how many pass each step and the causes of the failures,
grouped by their first error with the numbers and names taken out. The exit code is 0 unless a process fails.
"""

import argparse
import os
import re
import subprocess
import sys
import time
from collections import Counter, defaultdict
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent.parent


def default_cook():
    name = "rasm-cook.exe" if os.name == "nt" else "rasm-cook"
    for preset in ("x64-release", "x64-debug", "macOS-release", "macOS"):
        candidate = ROOT / "build" / preset / "tools" / "cook" / name
        if candidate.exists():
            return candidate
    sys.exit("rasm-cook not found: build with -DRASM_WEBGPU=ON (or -DRASM_METAL=ON for --target msl), or pass --cook")


# A failure's cause: its first error, without the file, line, column, Slang's _S names, numbers and quoted names.
def cause(error):
    text = re.sub(r"^Shader compilation diagnostics: ", "", error)
    text = re.sub(r"WebGPU: failed to create the shader '[^']*': ", "", text)
    text = re.sub(r"Metal: the shader '[^']*' \([^)]*\) did not compile: ", "", text)
    text = re.sub(r"Error while parsing WGSL: :\d+:\d+ ", "", text)
    text = re.sub(r"\S+\.slang[^(]*\(\d+\): ", "", text)
    text = re.sub(r"\b_S\d+\b", "_S", text)
    text = re.sub(r"'[^']*'", "'...'", text)
    text = re.sub(r"\b\d+\b", "N", text)
    text = re.sub(r"\s+", " ", text)
    return text[:150].strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--target", choices=["wgsl", "msl"], default="wgsl", help="wgsl (default): WebGPU's, through Tint; msl: Metal's, through Metal's compiler")
    parser.add_argument("--cook", help="rasm-cook built with Slang and RASM_WEBGPU or RASM_METAL (default: build/x64-release's, else x64-debug's, macOS-release's, macOS's)")
    parser.add_argument("--shaders", default=str(ROOT / "shaders"), help="the shader folder (default: the working tree's)")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="processes (default: one per hardware thread)")
    args = parser.parse_args()

    cook = Path(args.cook) if args.cook else default_cook()
    msl = args.target == "msl"
    OUT = ROOT / "build" / args.target
    OUT.mkdir(parents=True, exist_ok=True)
    jobs = max(1, args.jobs)
    start = time.monotonic()

    def run(index):
        report = OUT / f"report-{index}.txt"
        report.unlink(missing_ok=True)
        command = [str(cook), "shaders", "--shaders", args.shaders, "--out", str(report), "--target", args.target, "--shard", f"{index}/{jobs}"]
        return subprocess.run(command, capture_output=True, text=True, errors="replace", env={**os.environ, "RASM_WEBGPU_BACKEND": "null"})

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        results = list(pool.map(run, range(jobs)))
    failed = [i for i, result in enumerate(results) if result.returncode != 0 or not (OUT / f"report-{i}.txt").exists()]
    for i in failed:
        print(f"shard {i}/{jobs} failed (exit code {results[i].returncode}):\n{results[i].stdout[-2000:]}{results[i].stderr[-2000:]}")

    rows = []
    for i in range(jobs):
        path = OUT / f"report-{i}.txt"
        if path.exists():
            rows += [line.split("\t") for line in path.read_text(encoding="utf-8", errors="replace").splitlines() if line]
    rows.sort(key=lambda row: (row[0], row[1], row[2]))
    (OUT / "report.txt").write_text("".join("\t".join(row) + "\n" for row in rows), encoding="utf-8")

    skipped = [row for row in rows if row[3] == "skipped"]
    rows = [row for row in rows if row[3] != "skipped"]
    total = len(rows)
    slang = sum(row[3] == "ok" for row in rows)
    structs = sum(row[4] == "ok" for row in rows)
    backend = sum(row[5] == "ok" for row in rows)
    passed = sum(row[3] == "ok" and row[4] == "ok" and row[5] == "ok" for row in rows)
    compiler = "Metal" if msl else "Tint"
    left_out = "" if msl else f" ({len(skipped)} task and mesh shaders left out: WebGPU has none)"
    print(f"{total} shaders of the warm-up list, {'MSL' if msl else 'WGSL'} (Slang, then {compiler}), {time.monotonic() - start:.0f} s{left_out}:")
    print(f"  Slang compiles {slang}, structs match C++ {structs}, {compiler} takes {backend}, all three {passed}")
    causes = Counter()
    examples = defaultdict(list)
    for row in rows:
        step = "slang" if row[3] != "ok" else compiler.lower() if row[5] == "failed" else "structs" if row[4] != "ok" else None
        if step:
            key = f"{step}: {cause(row[6] if len(row) > 6 else '')}"
            causes[key] += 1
            examples[key].append(f"{row[0]} ({row[1]})")
    print("failures by first error (shaders, cause, an example):")
    for key, count in causes.most_common():
        print(f"  {count:4d}  {key}\n        e.g. {examples[key][0]}")
    print(f"report: {(OUT / 'report.txt').relative_to(ROOT)}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
