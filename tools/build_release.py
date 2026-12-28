#!/usr/bin/env python3
# Portal 2 VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Build a ready-to-upload release:  python tools/build_release.py --launcher 4.3.0 --mod 0.5.0

Builds the mod DLL, runs the tests, builds the launcher, writes release/Portal2VRComplete.zip and opens a filled-in
GitHub release page. Run without options and it asks for the versions. --skip-dll reuses the DLL in modfiles/bin.
It also refreshes the README screenshots in imgs/ (--skip-screenshots to leave them)."""
import argparse
import json
import re
import shutil
import subprocess
import sys
import os
import urllib.parse
import webbrowser
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INIT = ROOT / "launcher" / "p2vr" / "__init__.py"
MODVER = ROOT / "modfiles" / "version.json"


def run(*cmd, cwd=ROOT):
    print(">", *cmd, flush=True)
    subprocess.run([str(c) for c in cmd], cwd=cwd, check=True)


def repo():
    return re.search(r'GITHUB_REPO = "([^"]*)"', INIT.read_text(encoding="utf-8")).group(1)


def build_dll():
    vswhere = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if not vswhere.is_file():
        sys.exit("Visual Studio not found. Install it, or use --skip-dll.")
    found = subprocess.run([str(vswhere), "-latest", "-products", "*", "-requires", "Microsoft.Component.MSBuild",
                            "-find", r"MSBuild\**\Bin\MSBuild.exe"], capture_output=True, text=True).stdout.split("\n")
    if not found[0].strip():
        sys.exit("MSBuild not found.")
    run(found[0].strip(), "l4d2vr.sln", "/m", "/p:Configuration=Release", "/p:Platform=x86")


def screenshots():
    """Redraw the README pictures. A failure here is reported but doesn't stop the release."""
    script = ROOT / "tools" / "screenshots" / "make_screenshots.py"
    if subprocess.run([sys.executable, str(script), "--readme"], cwd=ROOT).returncode:
        print("WARNING: not all screenshots could be made; check imgs/ before committing.")


def ask(label, current):
    return input(f"{label} version [{current}] (Enter = keep): ").strip() or current


def check(label, version):
    version = version.lstrip("vV")
    if not re.fullmatch(r"\d+(\.\d+)*(-[\w.]+)?", version) or (label == "Launcher" and "-" in version):
        sys.exit(f"{label} version '{version}' is not valid. Use numbers like 4.3.0")
    return version


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--launcher", help="new launcher version, e.g. 4.3.0")
    ap.add_argument("--mod", help="new mod version, e.g. 0.5.0")
    ap.add_argument("--skip-dll", action="store_true")
    ap.add_argument("--skip-tests", action="store_true")
    ap.add_argument("--skip-screenshots", action="store_true")
    args = ap.parse_args()

    text = INIT.read_bytes().decode()
    launcher = re.search(r'__version__ = "([^"]*)"', text).group(1)
    mod = json.loads(MODVER.read_text(encoding="utf-8"))["tag"].lstrip("v")
    if len(sys.argv) == 1 and sys.stdin.isatty():
        args.launcher, args.mod = ask("Launcher", launcher), ask("Mod", mod)
    launcher = check("Launcher", args.launcher or launcher)
    mod = "v" + check("Mod", args.mod or mod)
    INIT.write_bytes(re.sub(r'__version__ = "[^"]*"', f'__version__ = "{launcher}"', text).encode())
    MODVER.write_text(json.dumps({"tag": mod}), encoding="utf-8")

    if not args.skip_dll:
        build_dll()
    if not args.skip_tests:
        run(sys.executable, "-m", "pytest", "tests", "-q", cwd=ROOT / "launcher")

    if not args.skip_screenshots:
        screenshots()

    out, work = ROOT / "release", ROOT / "build_out"
    for folder in (out, work):
        shutil.rmtree(folder, ignore_errors=True)
    out.mkdir()
    run(sys.executable, "-m", "PyInstaller", "build.spec", "--noconfirm", "--distpath", work / "dist",
        "--workpath", work / "temp", cwd=ROOT / "launcher")

    dist = work / "dist"
    # only the launcher's own pictures belong in a release, never the README screenshots
    extra = [f for f in dist.rglob("*") if f.is_file() and f.parent.name == "imgs"
             and not (f.name == "icon.png" or f.name.startswith("logo-"))]
    if extra:
        sys.exit("These pictures should not be in the release: " + ", ".join(str(f.relative_to(dist)) for f in extra))
    with zipfile.ZipFile(out / "Portal2VRComplete.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted((dist / "portal2_vr_complete").rglob("*")):
            if f.is_file() and f.suffix not in (".log", ".pdb"):
                z.write(f, f.relative_to(dist))

    tag = f"launcher-v{launcher}-mod-{mod}"
    page = f"https://github.com/{repo()}/releases/new?" + urllib.parse.urlencode({
        "tag": tag, "title": f"Launcher {launcher}, mod {mod[1:]}",
        "body": "Download Portal2VRComplete.zip, unzip it and run portal2_vr_complete.exe."})
    print(f"\nReady: {out / 'Portal2VRComplete.zip'}\nDrag that file onto the release page and press Publish release.\nCommit imgs/ too if the screenshots changed.\n{page}")
    if os.name == "nt":
        os.startfile(out)
        webbrowser.open(page)


if __name__ == "__main__":
    main()
