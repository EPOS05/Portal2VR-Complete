#!/usr/bin/env python3
# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Build a ready-to-upload release:  python tools/build_release.py --version 5.5.0 --portal2 0.8.1

--version is the project's number (launcher, tag and updates); --portal2 is the Portal 2 mod's own number.

Builds the mod DLL, runs the tests, builds the launcher, writes release/PortalVRComplete.zip and opens a filled-in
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
INIT = ROOT / "launcher" / "pvr" / "__init__.py"
MODVER = ROOT / "modfiles" / "version.json"
MODNUM = ROOT / "modfiles" / "mod_version.json"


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
    return input(f"{label} [{current}] (Enter = keep): ").strip() or current


def check(label, version):
    version = version.lstrip("vV")
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        sys.exit(f"{label} '{version}' is not valid. Use three numbers, like 5.5.0")
    return version


def description(portal2, before, launcher_notes):
    state = "unchanged" if portal2 == before else "updated"
    return (f"Portal 2 mod: {portal2} ({state})\nLauncher: {launcher_notes}\n\n"
            "Download PortalVRComplete.zip, unzip it and run portal_vr_complete.exe.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", help="new project version, e.g. 5.5.0")
    ap.add_argument("--portal2", help="the Portal 2 mod's own version, e.g. 0.8.1")
    ap.add_argument("--launcher-notes", help="what changed in the launcher (default: no changes)")
    ap.add_argument("--skip-dll", action="store_true")
    ap.add_argument("--skip-tests", action="store_true")
    ap.add_argument("--skip-screenshots", action="store_true")
    args = ap.parse_args()

    text = INIT.read_bytes().decode()
    current = re.search(r'__version__ = "([^"]*)"', text).group(1)
    before = json.loads(MODNUM.read_text(encoding="utf-8"))["version"]      # the last release's number
    interactive = len(sys.argv) == 1 and sys.stdin.isatty()
    if interactive:
        args.version = ask("Project version", current)
        args.portal2 = ask("Portal 2 mod version", before)
        args.launcher_notes = input("What changed in the launcher? (Enter = no changes): ").strip()
    version = check("Project version", args.version or current)
    portal2 = check("Portal 2 mod version", args.portal2 or before)
    INIT.write_bytes(re.sub(r'__version__ = "[^"]*"', f'__version__ = "{version}"', text).encode())
    MODVER.write_text(json.dumps({"tag": f"v{version}"}), encoding="utf-8")
    MODNUM.write_text(json.dumps({"version": portal2}), encoding="utf-8")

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
    with zipfile.ZipFile(out / "PortalVRComplete.zip", "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted((dist / "portal_vr_complete").rglob("*")):
            if f.is_file() and f.suffix not in (".log", ".pdb"):
                z.write(f, f.relative_to(dist))

    tag = f"launcher-v{version}-mod-v{version}"
    page = f"https://github.com/{repo()}/releases/new?" + urllib.parse.urlencode({
        "tag": tag, "title": f"Portal VR Complete {version}",
        "body": description(portal2, before, args.launcher_notes or "no changes")})
    print(f"\nReady: {out / 'PortalVRComplete.zip'}\nDrag that file onto the release page and press Publish release.\nCommit modfiles/version.json, modfiles/mod_version.json, launcher/pvr/__init__.py, and imgs/ if the screenshots changed.\n{page}")
    if os.name == "nt":
        os.startfile(out)
        webbrowser.open(page)


if __name__ == "__main__":
    main()
