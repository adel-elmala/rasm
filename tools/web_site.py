#!/usr/bin/env python3
"""Put the live examples' web pages into one folder that any web server can serve, for the docs site.

    python tools/web_site.py --pack build/macOS-release/examples/cooked/shaders.wgsl.rpak --out build/site/live
    python -m http.server --directory build/site        # then open http://localhost:8000/live/24_map_tiles.html

The pages come from the web preset (build/web/examples), and the shader pack from a build with Slang (its examples, or
rasm-cook shaders --target wgsl). Each page gets its title, a text with its credits, the files it fetches with their
licenses, the licenses of the libraries in the programs, and the pack, compressed: page.html unpacks it.
"""

import argparse
import array
import gzip
import json
import pathlib
import re
import shutil
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE = "https://github.com/adel-elmala/rasm/blob/main/examples"
GLTF_SAMPLES = "https://github.com/KhronosGroup/glTF-Sample-Assets"
CC_BY = '<a href="https://creativecommons.org/licenses/by/4.0/">CC BY 4.0</a>'

# Each page: its title, what it shows, its credits, the folders of assets/ it fetches from, and its program's arguments.
PAGES = {
    "24_map_tiles": (
        "A map in the browser",
        "32 x 32 km of terrain with roads and lakes, streamed tile by tile under a 48 MB limit. The colors show each tile's level of detail.",
        f"""Models from the <a href="{GLTF_SAMPLES}">glTF sample assets</a>: Fox by PixelMannen (CC0), rigged and animated by tomkranis and converted to glTF by @AsoboStudio
        and @scurest (both {CC_BY}); Cesium Man and Box Animated by Cesium ({CC_BY}); Lantern by Microsoft and Frank Galligan, and Animated Cube by UX3D (CC0).
        <a href="https://polyhaven.com/a/venice_sunset">Venice Sunset</a> by Greg Zaal, Poly Haven (CC0). Cesium's logo is its trademark.""",
        ["environments", "models/gltf/Fox", "models/gltf/CesiumMan", "models/gltf/LanternQuantized", "models/gltf/AnimatedCube", "models/gltf/BoxAnimated"], []),
    "28_point_cloud": (
        "A point cloud in the browser",
        "1.5 million points of a made-up laser scan, colored by height: from the side on the left, from above on the right.",
        "", [], ["--points", "1500000", "--density", "1", "--adaptive"]),
    "40_web_model": (
        "A model in the browser",
        "A glTF model with physically based materials.",
        f"""<a href="https://sketchfab.com/3d-models/ancient-egyptian-pottery-690932f4d1c3450da7af05aa4d801273">Ancient Egyptian Pottery</a> by
        <a href="https://sketchfab.com/stef.bracke">stef.bracke</a> ({CC_BY}).""",
        ["models/gltf/ancient_egyptian_pottery"], []),
    "43_guide_labs": (
        "The scenes of the guides' labs",
        'A road with shadows. <a href="?scene=lights">The yard of lights</a> and <a href="?scene=edges">the fence and the wheel</a> are the other two. '
        'They run inside the guides on <a href="../guides/cascaded-shadows.html">shadows</a>, <a href="../guides/clustered-lighting.html">lights</a> and <a href="../guides/msaa.html">anti-aliasing</a>.',
        "", [], []),
    "rasm_viewer": (
        "Point cloud viewer",
        "Open a LAS or LAZ file from your computer, or a COPC file from the web. The file stays on your computer. "
        'The map is loaded from <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a> and the ground\'s heights from <a href="https://registry.opendata.aws/terrain-tiles/">Terrain Tiles on AWS</a>. Both learn the area you look at; the panel turns them off. '
        'No scan at hand? <a href="?scan=https://s3.amazonaws.com/hobu-lidar/autzen-classified.copc.laz">Open Autzen Stadium</a> (81 MB, only the parts in view are downloaded).',
        "", [], []),
}
# A page's program, where it is not an example.
PROGRAMS = {"rasm_viewer": "https://github.com/adel-elmala/rasm/tree/main/apps/viewer"}
# The programs of a page's workers.
WORKERS = {"rasm_viewer": ["rasm_viewer_reader"]}


def compress_pack(data):
    """The shaders repeat each other's lines, too far apart for gzip to see: each different line is stored once, then
    which line comes next, as its distance from the line before. page.html does the reverse."""
    numbers = {}
    order = [numbers.setdefault(line, len(numbers)) for line in data.split(b"\n")]
    steps = array.array("i", [order[0]] + [b - a for a, b in zip(order, order[1:])])
    if sys.byteorder == "big":
        steps.byteswap()
    lines = b"\n".join(numbers)
    lines += b"\n" * (1 + -(len(lines) + 1) % 4)  # every line ends, and the steps start at a multiple of 4
    return gzip.compress(struct.pack("<III", len(data), len(numbers), len(lines)) + lines + steps.tobytes(), 9, mtime=0)


def write_licenses(build, path):
    """The licenses of everything in the programs, in one file: RASM's, the vcpkg packages' and Emscripten's libraries'."""
    files = {"RASM": ROOT / "LICENSE"}
    files.update({file.parent.name: file for file in build.glob("vcpkg_installed/wasm32-emscripten/share/*/copyright")})
    files.update({file.stem: file for file in (ROOT / "tools/package_licenses/web").glob("*.txt")})
    if len(files) < 10:
        sys.exit(f"{build} has no vcpkg packages, whose licenses the site needs")
    path.write_text("\n\n".join(f"{'=' * 20} {name}\n\n{files[name].read_text(encoding='utf-8', errors='replace')}" for name in sorted(files, key=str.lower)), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--page", type=pathlib.Path, default=ROOT / "build/web/examples", help="the folder with the pages")
    parser.add_argument("--pack", type=pathlib.Path, required=True, help="the WGSL shader pack")
    parser.add_argument("--out", type=pathlib.Path, required=True)
    args = parser.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "shaders.wgsl.rpak").write_bytes(compress_pack(args.pack.read_bytes()))
    write_licenses(args.page.parent, args.out / "licenses.txt")
    for name, (title, text, credits, assets, arguments) in PAGES.items():
        page = (args.page / f"{name}.html").read_text(encoding="utf-8")
        program = PROGRAMS.get(name, f"{SOURCE}/{name}/main.cpp")
        about = f'<p>{text} Drawn by <a href="../index.html">RASM</a> with WebGPU. <a href="{program}">The program</a>. <a href="licenses.txt">Its licenses</a>.</p>\n'
        about += f"<p><small>{credits}</small></p>\n" if credits else ""
        # A Release build takes the quotes away.
        for old, new in (("<title>RASM in the browser</title>", f"<title>{title} - RASM</title>"), (r"var Module ?= ?\{", f"var Module = {{arguments: {json.dumps(arguments)},"),
                         ('<div id="?about"?></div>', f'<div id="about">\n{about}</div>')):
            page, count = re.subn(old, lambda _, new=new: new, page)
            if count != 1:
                sys.exit(f"{name}.html has no {old}: is examples/page.html newer than the build?")
        (args.out / f"{name}.html").write_text(page, encoding="utf-8")
        for program in [name, *WORKERS.get(name, [])]:
            for end in (".js", ".wasm"):
                shutil.copy(args.page / (program + end), args.out)
        for folder in assets:
            shutil.copytree(ROOT / "assets" / folder, args.out / "assets" / folder, dirs_exist_ok=True)
    for name in PAGES:
        code = sum(len(gzip.compress((args.out / (program + end)).read_bytes(), 9)) for program in [name, *WORKERS.get(name, [])] for end in (".js", ".wasm"))
        print(f"{name}: program {code / 1e6:.2f} MB, shaders {(args.out / 'shaders.wgsl.rpak').stat().st_size / 1e6:.2f} MB")
    print(f"{args.out}: {sum(f.stat().st_size for f in args.out.rglob('*') if f.is_file()) / 1e6:.0f} MB in all")


if __name__ == "__main__":
    main()
