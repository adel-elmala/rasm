"""The SPIR-V of every shader the renderer can ask for, before and after a shader change: the proof that a refactor of
the shaders (development plan, phase 6: GpuPtr) leaves Vulkan's code as it was.

    python tools/spirv_compare.py [--base main] [--head shaders] [--cook <rasm-cook>] [--show 40]

--base and --head each name a git revision (its shaders/ folder, taken with git archive), a folder of shaders, or a
shader pack (.rpak). A revision or a folder is cooked with rasm-cook shaders (default: the x64-release build's) into
build/spirv/, which compiles every variant of the warm-up list (src/renderer/pipelineWarmup.cpp), the list the shader
pack ships. The default compares main's shaders with the working tree's.

The shaders of the two packs are matched by their variant key (name, entry point and defines), and each one is
disassembled with spirv-dis (Vulkan SDK). Debug names (OpName, OpMemberName, OpSource, OpString, OpLine, ...) are left
out and the ids renumbered in the order they first appear, so two modules are "same" when they hold the same
instructions in the same order. The struct layouts the pack keeps for the startup checks are compared too. The exit
code is 1 when any shader differs or is missing on one side.
"""

import argparse
import difflib
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build" / "spirv"
PACK_MAGIC = 0x4B415052
TARGET_SPIRV = 0  # ShaderCompiler::Target, in the header from version 3
DEBUG_OPS = {"OpName", "OpMemberName", "OpSource", "OpSourceContinued", "OpSourceExtension", "OpString", "OpLine",
             "OpNoLine", "OpModuleProcessed"}
ID = re.compile(r"%(\w+)")


class Reader:
    def __init__(self, data, position=0):
        self.data = data
        self.position = position

    def number(self):
        value = struct.unpack_from("<I", self.data, self.position)[0]
        self.position += 4
        return value

    def number64(self):
        value = struct.unpack_from("<Q", self.data, self.position)[0]
        self.position += 8
        return value

    def string(self):
        size = self.number()
        text = self.data[self.position:self.position + size].decode("utf-8", "replace")
        self.position += size
        return text

    def skip_layouts(self):
        for _ in range(self.number()):
            self.string()
            self.number()
            for _ in range(self.number()):
                self.string()
                self.number()
                self.string()
            for _ in range(self.number()):
                self.string()
                self.string()
                self.number()
                self.number()
                self.number()
                self.number()
                self.number()


# The pack's format is src/renderer/shaderPack.cpp's writeShaderPack, each shader's encodeCachedShader (shaderCache.cpp).
def read_pack(path):
    data = path.read_bytes()
    header = Reader(data)
    if header.number() != PACK_MAGIC:
        sys.exit(f"{path}: not a shader pack")
    if header.number() >= 3 and header.number() != TARGET_SPIRV:
        sys.exit(f"{path}: not a SPIR-V pack")
    index_size = header.number64()
    payload_start = header.position + index_size + 8
    index = Reader(data, header.position)
    index.string()
    index.string()
    for _ in range(index.number()):
        code_size = index.number()
        index.position += code_size
        index.string()
        index.skip_layouts()
    shaders = {}
    for _ in range(index.number()):
        index.number64()
        index.number64()
        variant = (index.number64(), index.number64())
        name = index.string()
        entry = index.string()
        offset = index.number64()
        size = index.number64()
        index.number64()
        payload = Reader(data, payload_start + offset)
        code_size = payload.number()
        code = data[payload.position:payload.position + code_size]
        layouts = data[payload.position + code_size:payload_start + offset + size]
        shaders[variant] = {"name": f"{name} {entry} {variant[0]:016x}"[:80], "code": code, "layouts": layouts}
    return shaders


def find_tool(name):
    found = shutil.which(name)
    if found:
        return found
    sdk = os.environ.get("VULKAN_SDK")
    for folder in ("Bin", "bin"):
        candidate = Path(sdk or "") / folder / (name + (".exe" if os.name == "nt" else ""))
        if sdk and candidate.exists():
            return str(candidate)
    sys.exit(f"{name} not found: install the Vulkan SDK or put it on PATH")


def default_cook():
    name = "rasm-cook.exe" if os.name == "nt" else "rasm-cook"
    for preset in ("x64-release", "x64-debug", "macOS-release", "macOS"):
        candidate = ROOT / "build" / preset / "tools" / "cook" / name
        if candidate.exists():
            return candidate
    sys.exit("rasm-cook not found: build the x64-release preset, or pass --cook")


def export_revision(rev):
    found = subprocess.run(["git", "rev-parse", "--verify", "--quiet", rev + "^{commit}"], cwd=ROOT, capture_output=True,
                           text=True)
    if found.returncode != 0:
        sys.exit(f"{rev}: not a shader pack, a shader folder or a git revision")
    sha = found.stdout.strip()
    folder = OUT / "src" / sha[:12]
    if not (folder / "shaders").exists():
        archive = subprocess.run(["git", "archive", "--format=tar", sha, "shaders"], cwd=ROOT, check=True,
                                 capture_output=True).stdout
        folder.mkdir(parents=True, exist_ok=True)
        with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
            try:
                tar.extractall(folder, filter="data")
            except TypeError:  # Python before 3.12 without the filter backport: git's own archive
                tar.extractall(folder)
    return folder / "shaders", sha[:12]


def get_pack(source, label, cook):
    path = Path(source)
    if path.suffix == ".rpak" and path.exists():
        return path
    if path.is_dir():
        shaders, tag = path, "tree"
    else:
        shaders, tag = export_revision(source)
    pack = OUT / f"{label}-{tag}.rpak"
    pack.unlink(missing_ok=True)
    result = subprocess.run([str(cook), "shaders", "--shaders", str(shaders), "--out", str(pack)], capture_output=True,
                            text=True)
    if result.returncode != 0:
        sys.exit(f"rasm-cook failed on {shaders}:\n{result.stdout}{result.stderr}")
    return pack


def normalize(spirv_dis, code, scratch):
    scratch.write_bytes(code)
    text = subprocess.run([spirv_dis, "--raw-id", "--no-header", "--no-color", str(scratch)], check=True,
                          capture_output=True, text=True).stdout
    ids = {}
    lines = []
    for line in text.splitlines():
        words = line.split()
        op = next((word for word in words if word.startswith("Op")), "")
        if not words or op in DEBUG_OPS:
            continue
        lines.append(ID.sub(lambda m: "%" + str(ids.setdefault(m.group(1), len(ids))), " ".join(words)))
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--base", default="main", help="git revision, shader folder or .rpak (default: main)")
    parser.add_argument("--head", default=str(ROOT / "shaders"), help="git revision, shader folder or .rpak (default: the working tree)")
    parser.add_argument("--cook", help="rasm-cook built with Slang (default: build/x64-release's)")
    parser.add_argument("--show", type=int, default=40, help="diff lines shown per different shader")
    args = parser.parse_args()

    OUT.mkdir(parents=True, exist_ok=True)
    cook = Path(args.cook) if args.cook else None
    needs_cook = any(not (Path(source).suffix == ".rpak" and Path(source).exists()) for source in (args.base, args.head))
    if needs_cook and cook is None:
        cook = default_cook()
    base = read_pack(get_pack(args.base, "base", cook))
    head = read_pack(get_pack(args.head, "head", cook))
    spirv_dis = find_tool("spirv-dis")

    common = sorted(set(base) & set(head), key=lambda key: base[key]["name"])
    scratch = OUT / "scratch"
    scratch.mkdir(exist_ok=True)

    def compare(item):
        number, key = item
        a = normalize(spirv_dis, base[key]["code"], scratch / f"{number}a.spv")
        b = normalize(spirv_dis, head[key]["code"], scratch / f"{number}b.spv")
        return key, a, b

    different = []
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
        for key, a, b in pool.map(compare, enumerate(common)):
            layouts_same = base[key]["layouts"] == head[key]["layouts"]
            if a != b or not layouts_same:
                different.append(key)
                print(f"DIFFERENT  {base[key]['name']}" + ("" if layouts_same else "  (struct layouts differ)"))
                if a != b:
                    for line in list(difflib.unified_diff(a, b, "base", "head", n=2, lineterm=""))[:args.show]:
                        print("    " + line)
    only_base = sorted(base[key]["name"] for key in set(base) - set(head))
    only_head = sorted(head[key]["name"] for key in set(head) - set(base))
    for name in only_base:
        print(f"ONLY BASE  {name}")
    for name in only_head:
        print(f"ONLY HEAD  {name}")
    print(f"{len(common)} shaders in both: {len(common) - len(different)} same (up to ids and debug names), "
          f"{len(different)} different; {len(only_base)} only in base, {len(only_head)} only in head")
    return 1 if different or only_base or only_head else 0


if __name__ == "__main__":
    sys.exit(main())
