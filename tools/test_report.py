"""Run every RASM example on this machine and pack the results into a zip file, for a platform report:
https://github.com/adel-elmala/rasm/issues/new?template=platform_report.yml

    python3 tools/test_report.py                            # the examples built with this system's Release preset
    python3 tools/test_report.py --examples <folder>        # the examples in a folder, such as a downloaded release
                                 [--backend vulkan|d3d12|metal|webgpu] [--only 02_gltf,05_city] [--out rasm-report.zip]

Each example runs without a window for 60 frames, with the validation layer when it is installed, and saves its last
frame. The zip holds:
  report.md     the system, the GPU and its driver, and a table of the examples: paste it into the form
  images/       the last frame of each example
  logs/         what each example printed
When that is more than GitHub takes in one file, the last images go into a second zip (rasm-report-2.zip).

Nothing is sent anywhere. The logs name files on this machine, so your home folder, user name and computer name are replaced;
look through the zip before you attach it, because a GitHub issue is public.

Exit code 0 when every example ran without an error. Python 3.8 or newer, and nothing else to install.
"""

import argparse
import getpass
import os
import platform
import re
import shutil
import signal
import subprocess
import sys
import time
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PRESETS = {"Windows": "x64-release", "Darwin": "macOS-release"}
RUN_ARGS = ["--headless", "--fixed-step", "--wait-for-loads", "--frames", "60"]
TIMEOUT_SECONDS = 300
# The startup lines that say what the GPU and its driver can do (src/rhi/*/*Device.cpp).
FACTS = re.compile(r"Vulkan loader|GPU|Texture compression|64-bit buffer atomics|push constants:|Independent blend|sync compute|"
                   r"oad uploads|Mesh shaders|Host image copy|^Metal: |^D3D12|^WebGPU|validation", re.IGNORECASE)
PART_BYTES = 20 * 1000 * 1000     # of files in one zip: GitHub takes 25 MB an attachment


def run_text(command):
    """A program's output, or "" when it is not installed or fails."""
    try:
        done = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=60)
        return done.stdout.decode("utf-8", "replace").strip() if done.returncode == 0 else ""
    except (OSError, subprocess.TimeoutExpired):
        return ""


def private_patterns():
    """What anonymize() replaces: this user's home folder, user name and computer name, and Windows' short folder names."""
    ignore = re.IGNORECASE      # Windows paths come in any case
    patterns = []
    home = os.path.expanduser("~")
    if os.path.dirname(home) != home:       # some containers have / as home
        parts = [re.escape(part) for part in re.split(r"[\\/]+", home)]
        patterns.append((re.compile(r"[\\/]{1,2}".join(parts) + r"(?![\w~-])", ignore), "~"))     # any slash, once or escaped
    try:
        user = getpass.getuser()
    except Exception:       # no user name to find, so none to replace
        user = ""
    names = [(os.path.basename(home), "<user>"), (user, "<user>"), (platform.node(), "<computer>"), (platform.node().split(".")[0], "<computer>")]
    for name, shown in sorted(names, key=lambda pair: -len(pair[0])):
        if len(name) > 2:
            patterns.append((re.compile(r"(?<![^\W_])" + re.escape(name) + r"(?![^\W_])", ignore), shown))
        elif name:      # too short to look for in the text, so only as a folder's whole name
            patterns.append((re.compile(r"(?<=[\\/])" + re.escape(name) + r"(?=[\\/])", ignore), shown))
    patterns.append((re.compile(r"(?<=[\\/])[^\\/\s~]{1,6}~\d(?=[\\/])"), "<folder>"))      # ADELEL~1
    return patterns


def anonymize(text):
    for pattern, shown in private_patterns():
        text = pattern.sub(shown, text)
    return text


def decode(output):
    """RASM logs UTF-8, but a path from the command line is in Windows' code page."""
    try:
        return output.decode("utf-8")
    except UnicodeDecodeError:
        return output.decode("mbcs" if os.name == "nt" else "utf-8", "replace")


def system_facts():
    system = platform.system()
    if system == "Darwin":
        name = "macOS " + platform.mac_ver()[0]
        cpu = run_text(["sysctl", "-n", "machdep.cpu.brand_string"])
    elif system == "Windows":
        name = "Windows " + platform.version()
        cpu = platform.processor()
    else:
        name = system + " " + platform.release()
        if os.path.isfile("/etc/os-release"):
            with open("/etc/os-release", encoding="utf-8") as file:
                found = re.search(r'^PRETTY_NAME="?([^"\n]*)', file.read(), re.MULTILINE)
            name = (found.group(1) + ", " if found else "") + name
        cpu = ""
        if os.path.isfile("/proc/cpuinfo"):
            with open("/proc/cpuinfo", encoding="utf-8", errors="replace") as file:
                found = re.search(r"^model name\s*:\s*(.*)$", file.read(), re.MULTILINE)
            cpu = found.group(1) if found else ""
        if os.environ.get("XDG_SESSION_TYPE"):
            name += ", " + os.environ["XDG_SESSION_TYPE"]
    return [("System", name + ", " + platform.machine()), ("CPU", cpu or "not known")]


def rasm_version(examples_dir):
    """A release's examples have a VERSION.txt beside them; a build is its commit."""
    path = os.path.join(examples_dir, "VERSION.txt")
    if os.path.isfile(path):
        with open(path, encoding="utf-8") as file:
            return file.read().strip()
    commit = run_text(["git", "describe", "--always", "--dirty", "--tags"])
    return commit or "not known"


def find_examples(folder, only):
    names = []
    for entry in sorted(os.listdir(folder)):
        name, extension = os.path.splitext(entry)
        if not re.match(r"^\d\d_\w+$", name) or extension.lower() not in ("", ".exe"):
            continue
        path = os.path.join(folder, entry)
        if os.path.isfile(path) and os.access(path, os.X_OK) and (not only or name in only):
            names.append((name, path))
    return names


def exit_text(code):
    if code < 0:        # POSIX: ended by a signal
        try:
            return "crash, " + signal.Signals(-code).name
        except ValueError:
            return "crash, signal %d" % -code
    if code >= 0x80000000:      # Windows: an exception, such as 0xC0000005
        return "crash, 0x%08X" % code
    return "exit code %d" % code


def message_counts(log):
    """RASM logs through spdlog ([error], [warning]), and the Vulkan validation messages as [ERROR: Validation]."""
    errors = re.findall(r"\] \[(?:error|critical)\]|^\[ERROR: |Assertion failed", log, re.MULTILINE)
    warnings = re.findall(r"\] \[warning\]|^\[WARNING: ", log, re.MULTILINE)
    return len(errors), len(warnings)


def run_example(name, path, args, folder):
    # It runs in the images' folder, so --out, which it prints, names no folder of this machine.
    images = os.path.join(folder, "images")
    image = name + ".png"
    command = [path] + RUN_ARGS + ["--out", image] + (["--backend", args.backend] if args.backend else [])
    start = time.monotonic()
    try:
        done = subprocess.run(command, cwd=images, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=TIMEOUT_SECONDS)
        output, problem = done.stdout, "" if done.returncode == 0 else exit_text(done.returncode)
    except subprocess.TimeoutExpired as expired:
        output, problem = expired.stdout or b"", "did not end in %d s" % TIMEOUT_SECONDS
    except OSError as error:
        output, problem = b"", "did not start: %s" % error
    seconds = time.monotonic() - start
    log = decode(output)
    if not problem and not os.path.isfile(os.path.join(images, image)):
        problem = "wrote no image"
    with open(os.path.join(folder, "logs", name + ".log"), "w", encoding="utf-8", newline="") as file:
        file.write(anonymize(log))
    errors, warnings = message_counts(log)
    return {"name": name, "problem": problem, "errors": errors, "warnings": warnings, "seconds": seconds, "log": log}


def gpu_facts(results):
    """The device's startup lines, from the first example that printed them."""
    for result in results:
        facts = []
        wanted = False
        for line in result["log"].splitlines():
            entry = re.match(r"^\[[^\]]*\] \[(\w+)\] (.*)", line)
            if entry:
                wanted = entry.group(1) == "info" and FACTS.search(entry.group(2)) is not None
                line = entry.group(2)
            elif not line.startswith(("\t", " ")):      # not the rest of an entry of several lines
                wanted = False
            if wanted:
                facts.append(line.replace("\t", " ").strip())
        if facts:
            return facts
    return []


def vulkan_summary():
    """vulkaninfo's devices, without the ids that name this one GPU."""
    lines = run_text(["vulkaninfo", "--summary"]).splitlines()
    start = next((i for i, line in enumerate(lines) if line.startswith("Devices:")), len(lines))
    return [line for line in lines[start:] if "UUID" not in line and line.strip()]


def write_report(results, facts, args, folder):
    failed = [r for r in results if r["problem"] or r["errors"]]
    lines = ["# RASM test report", ""]
    lines += ["- **%s:** %s" % fact for fact in facts]
    lines += ["- **Backend:** %s" % (args.backend or "the examples' own (Vulkan, unless RASM was built without it; Metal in a macOS package)"),
              "- **Result:** %d of %d examples ran without an error" % (len(results) - len(failed), len(results)), ""]
    lines += ["| Example | Result | Errors | Warnings | Seconds |", "|---|---|---|---|---|"]
    for r in results:
        verdict = r["problem"] or ("ran, with errors" if r["errors"] else "OK")
        lines.append("| %s | %s | %d | %d | %.1f |" % (r["name"], verdict, r["errors"], r["warnings"], r["seconds"]))
    for title, text in (("What RASM found", gpu_facts(results)), ("vulkaninfo --summary", vulkan_summary())):
        if text:
            lines += ["", "## " + title, "", "```"] + text + ["```"]
    for r in failed:
        lines += ["", "## The end of %s's log" % r["name"], "", "```"] + r["log"].splitlines()[-20:] + ["```"]
    with open(os.path.join(folder, "report.md"), "w", encoding="utf-8") as file:
        file.write(anonymize("\n".join(lines) + "\n"))
    return failed


def main():
    parser = argparse.ArgumentParser(description="Run every RASM example and pack the results for a platform report.")
    parser.add_argument("--examples", help="the folder with the examples (default: this system's Release build, else its Debug build)")
    parser.add_argument("--backend", choices=["vulkan", "d3d12", "metal", "webgpu"], help="the graphics API (default: Vulkan, or Metal in a macOS package)")
    parser.add_argument("--only", help="examples to run, by name, with commas between them")
    parser.add_argument("--out", default="rasm-report.zip", help="the zip file to write (rasm-report.zip)")
    args = parser.parse_args()

    folder = args.examples
    if not folder and os.path.isfile(os.path.join(os.path.dirname(os.path.abspath(__file__)), "VERSION.txt")):
        folder = os.path.dirname(os.path.abspath(__file__))     # a downloaded release: the script lies beside its examples
    if not folder:
        release = PRESETS.get(platform.system(), "linux-release")
        builds = [os.path.join(ROOT, "build", preset, "examples") for preset in (release, release.replace("-release", ""), "x64-debug")]
        folder = next((build for build in builds if os.path.isdir(build)), builds[0])
    if not os.path.isdir(folder):
        sys.exit("error: no examples in %s. Build RASM first, or name a folder with --examples." % folder)
    folder = os.path.abspath(folder)
    examples = find_examples(folder, args.only.split(",") if args.only else None)
    if not examples:
        sys.exit("error: no example found in %s." % folder)

    out = os.path.abspath(args.out if args.out.lower().endswith(".zip") else args.out + ".zip")
    stem, extension = os.path.splitext(out)
    work = stem
    if os.path.exists(work):
        sys.exit("error: %s exists; move it away, or name another file with --out." % work)
    for part in ("images", "logs"):
        os.makedirs(os.path.join(work, part))
    try:
        results = []
        print("Running %d examples from %s. The first run compiles shaders, so it takes a few minutes." % (len(examples), folder))
        for name, path in examples:
            result = run_example(name, path, args, work)
            results.append(result)
            print("  %-22s %-24s %3d errors, %3d warnings, %5.1f s" % (name, result["problem"] or "OK", result["errors"], result["warnings"], result["seconds"]), flush=True)
        failed = write_report(results, [("RASM", rasm_version(folder))] + system_facts(), args, work)
        # report.md and the logs first, then the images, which fill more zips when one is too large for GitHub.
        paths = [os.path.join(base, file) for base, _, files in os.walk(work) for file in files]
        paths.sort(key=lambda path: (path.endswith(".png"), path))
        parts = [[]]
        size = 0
        for path in paths:
            if parts[-1] and size + os.path.getsize(path) > PART_BYTES:
                parts.append([])
                size = 0
            parts[-1].append(path)
            size += os.path.getsize(path)
        # A larger earlier report's other parts, which would look like this one's.
        beside = os.path.dirname(out)
        for old in os.listdir(beside):
            if re.fullmatch(re.escape(os.path.basename(stem)) + r"-[2-9]" + re.escape(extension), old):
                os.remove(os.path.join(beside, old))
        written = [out] + ["%s-%d%s" % (stem, i, extension) for i in range(2, len(parts) + 1)]
        for name, part in zip(written, parts):
            with zipfile.ZipFile(name, "w", zipfile.ZIP_DEFLATED) as archive:
                for path in part:
                    archive.write(path, os.path.relpath(path, work))
    finally:
        shutil.rmtree(work, ignore_errors=True)

    print("%d of %d examples ran without an error." % (len(results) - len(failed), len(results)))
    for name in written:
        print("Wrote %s (%.1f MB)." % (name, os.path.getsize(name) / 1e6))
    print("Look through %s, then attach %s to a platform report:" % (("it", "it") if len(written) == 1 else ("them", "all of them")))
    print("https://github.com/adel-elmala/rasm/issues/new?template=platform_report.yml")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
