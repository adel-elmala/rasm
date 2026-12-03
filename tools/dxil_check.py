"""Every shader of the warm-up list compiled to DXIL, shader model 6.6, with its structs checked against the C++ ones:
the check that the shaders stay portable to D3D12 (development plan, phase 6), which CI runs. The shards are then merged
into build/dxil/shaders.rpak, a shader pack of every renderer shader's DXIL, which tools/image_tests.py --backend d3d12
gives the image tests, so they compile no renderer shader (DXC takes minutes for them on CI's four threads).

    python tools/dxil_check.py [--cook <rasm-cook>] [--shaders shaders] [--jobs N]

It runs rasm-cook shaders --target dxil in N processes, each with --shard i/N and one thread: DXC, which Slang runs
inside the process, gets little faster with more threads of one process, and as much faster with more processes. Each
shard writes build/dxil/shard-<i>.rpak, from nothing: a pack kept from a run before would skip the struct checks of
the shaders it already holds. The merge (rasm-cook shaders --from) compiles nothing. rasm-cook needs DXC beside it:
build with -DRASM_D3D12=ON. The exit code is 1 when any shader does not compile or its structs do not match.
"""

import argparse
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "dxil"
PACK = OUT / "shaders.rpak"
SUMMARY = re.compile(r"rasm-cook shaders: .*: (\d+) shaders, (\d+) compiled, (\d+) kept")


def default_cook():
    name = "rasm-cook.exe" if os.name == "nt" else "rasm-cook"
    for preset in ("x64-release", "x64-debug"):
        candidate = ROOT / "build" / preset / "tools" / "cook" / name
        if candidate.exists():
            return candidate
    sys.exit("rasm-cook not found: build the x64-release preset with -DRASM_D3D12=ON, or pass --cook")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--cook", help="rasm-cook built with Slang and RASM_D3D12 (default: build/x64-release's)")
    parser.add_argument("--shaders", default=str(ROOT / "shaders"), help="the shader folder (default: the working tree's)")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="processes (default: one per hardware thread)")
    args = parser.parse_args()

    cook = Path(args.cook) if args.cook else default_cook()
    OUT.mkdir(parents=True, exist_ok=True)
    jobs = max(1, args.jobs)
    start = time.monotonic()

    def run(index):
        (OUT / f"shard-{index}.rpak").unlink(missing_ok=True)
        command = [str(cook), "shaders", "--shaders", args.shaders, "--out", str(OUT / f"shard-{index}.rpak"), "--target", "dxil",
                   "--threads", "1", "--shard", f"{index}/{jobs}"]
        return subprocess.run(command, capture_output=True, text=True, errors="replace")

    with ThreadPoolExecutor(max_workers=jobs) as pool:
        results = list(pool.map(run, range(jobs)))

    PACK.unlink(missing_ok=True)
    shaders = 0
    failed = False
    for index, result in enumerate(results):
        found = SUMMARY.search(result.stdout + result.stderr)
        if result.returncode != 0 or not found:
            failed = True
            print(f"shard {index}/{jobs} FAILED:")
            print(result.stdout + result.stderr)
            continue
        shaders += int(found.group(1))
    print(f"{shaders} shaders compiled to DXIL sm_6_6 in {jobs} processes ({time.monotonic() - start:.0f} s)" +
          ("; some shards FAILED" if failed else ""))
    if failed:
        return 1

    # One pack of every shard's shaders: each is kept from its shard (--from), none compiled.
    command = [str(cook), "shaders", "--shaders", args.shaders, "--out", str(PACK), "--target", "dxil", "--threads", "1"]
    for index in range(jobs):
        command += ["--from", str(OUT / f"shard-{index}.rpak")]
    result = subprocess.run(command, capture_output=True, text=True, errors="replace")
    found = SUMMARY.search(result.stdout + result.stderr)
    if result.returncode != 0 or not found or int(found.group(2)) != 0 or int(found.group(1)) != shaders:
        print("merging the shards FAILED:")
        print(result.stdout + result.stderr)
        return 1
    print(f"{PACK}: {shaders} shaders")
    return 0


if __name__ == "__main__":
    sys.exit(main())
