#!/usr/bin/env python3
# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Build a ready-to-upload release:  python tools/build_release.py --version 5.6.0 --portal2 0.8.2 --portal1 0.1.0

--version is the project's number (launcher, tag and updates); --portal2 and --portal1 are each mod's own number.

Builds both mod DLLs, runs the tests, builds the launcher, writes release/PortalVRComplete.zip and opens a filled-in
GitHub release page. Run without versions and it asks for them, and for a note on what changed.
For each version, Enter takes the suggested number and K keeps the current one. Changed files are listed by comparing
with tools/last_release.json, which every finished build writes (commit it). git is not needed for that.
The launcher's changes are detected by itself; --force-launcher makes everyone reinstall it anyway (after upgrading
Python or a library, say). --skip-dll reuses the DLLs in modfiles*/bin.
It also refreshes the README screenshots in imgs/ (--skip-screenshots to leave them)."""
import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
import os
import time
import urllib.parse
import webbrowser
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INIT = ROOT / "launcher" / "pvr" / "__init__.py"
REBUILD = ROOT / "launcher" / "rebuild.txt"             # written by --force-launcher; commit it
# what the built launcher is made from (build.spec)
LAUNCHER_FILES = ("launcher/main.py", "launcher/pvr/**/*.py", "launcher/assets/**/*", "launcher/icon.ico",
                  "launcher/build.spec", "launcher/requirements.txt", "launcher/rebuild.txt", "imgs/logo-*.png",
                  "imgs/icon.png", "COPYING", "THIRD_PARTY_NOTICES.md")
MODDIR = ROOT / "modfiles"
P1DIR = ROOT / "modfiles_portal1"
# what the last finished build was made from: its version numbers and a code per file
RECORD = "tools/last_release.json"
MOD_SOURCES = ("L4D2VR", "dxvk", "thirdparty", "l4d2vr.sln")         # both mod DLLs are built from these
BUILD_OUTPUT_DIRS = {"debug", "release", "x86", "x64", "obj", ".vs", "__pycache__"}
BUILD_OUTPUT_FILES = {".obj", ".pdb", ".ilk", ".idb", ".pch", ".iobj", ".ipdb", ".tlog", ".log", ".user", ".suo",
                      ".pyc", ".bak", ".orig", ".swp", ".tmp"}
SHOWN = 30                                                           # changed files listed per part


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
    build = (found[0].strip(), "l4d2vr.sln", "/m", "/p:Configuration=Release", "/p:Platform=x86")
    run(*build)                          # Portal 2, into modfiles/bin
    run(*build, "/p:PortalGame=1")       # Portal, into modfiles_portal1/bin


def screenshots():
    """Redraw the README pictures. A failure here is reported but doesn't stop the release."""
    script = ROOT / "tools" / "screenshots" / "make_screenshots.py"
    if subprocess.run([sys.executable, str(script), "--readme"], cwd=ROOT).returncode:
        print("WARNING: not all screenshots could be made; check imgs/ before committing.")


def committed(path):
    """The JSON in `path` as of the last commit, {} if it isn't in it. Without git: the file as it is now."""
    name = path.relative_to(ROOT).as_posix()
    try:
        if subprocess.run(["git", "rev-parse", "--verify", "-q", "HEAD"], cwd=ROOT, capture_output=True).returncode == 0:
            shown = subprocess.run(["git", "show", f"HEAD:./{name}"], cwd=ROOT, capture_output=True, encoding="utf-8")
            return json.loads(shown.stdout) if shown.returncode == 0 else {}
    except OSError:
        pass                                             # git is not installed
    print(f"WARNING: no git history; comparing {name} with the file on disk.")
    return json.loads(path.read_text(encoding="utf-8")) if path.is_file() else {}


def committed_info(folder):
    """What the mod folder said about itself in the last commit, {} if it said nothing."""
    return committed(folder / "info.json")


def current_number(folder):
    """The mod's number on disk, from info.json."""
    try:
        return json.loads((folder / "info.json").read_text(encoding="utf-8"))["version"]
    except (OSError, ValueError, KeyError, TypeError):
        sys.exit(f"No mod version in {folder.name}/info.json")


def changed_since_release(folder):
    """Mod code and files changed since the commit that last wrote the folder's info.json. Empty without git history."""
    def git(*args):
        return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, encoding="utf-8").stdout.split("\n")
    try:
        last = git("log", "-1", "--format=%H", "--", f"{folder}/info.json")[0]
        if not last:
            return []
        where = ["L4D2VR", "dxvk", "thirdparty", "l4d2vr.sln", folder]
        names = git("diff", "--name-only", "--relative", last, "--", *where)
        names += git("ls-files", "--others", "--exclude-standard", "--", *where)
    except OSError:
        return []                                        # git is not installed
    # d3d9.dll is rebuilt every time, so its bytes differ even when the mod didn't change
    return [n for n in names if n and n != f"{folder}/info.json" and Path(n).name != "d3d9.dll"]


def launcher_files(root):
    return sorted({f for pattern in LAUNCHER_FILES for f in root.glob(pattern) if f.is_file()},
                  key=lambda f: f.relative_to(root).as_posix())


def content(root, f):
    """A launcher file's bytes without what doesn't count: line endings, the version and the launcher code."""
    data = f.read_bytes()
    if f.suffix in (".py", ".spec", ".txt", ".md", ".json", ".svg") or f.name == "COPYING":
        data = data.replace(b"\r\n", b"\n")
    if f.relative_to(root).as_posix() == "launcher/pvr/__init__.py":
        data = re.sub(rb'__(version|build)__ = "[^"]*"', b"", data)
    return data


PORTAL1_DEFINE = "P2VR_PORTAL1"
# never part of a mod DLL
NOT_BUILT = {"L4D2VR/l4d2vr.vcxproj.filters", "L4D2VR/menu/test_menu.cpp"}


def one_game(code, portal1):
    """C++ source as one game's build sees it: the other game's #ifdef P2VR_PORTAL1 blocks are taken out.
    Only the plain forms are read; anything more involved stays in, so it counts for both."""
    kept, stack = [], []          # stack: [is about Portal, lines are wanted]
    for line in code.split(b"\n"):
        line = line.rstrip(b"\r")
        directive = re.match(rb"\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b([^/]*)", line)
        if directive:
            word, what = directive.group(1).decode(), directive.group(2).strip().decode("latin-1")
            if word.startswith("if"):
                plain = {"ifdef": {PORTAL1_DEFINE: True}, "ifndef": {PORTAL1_DEFINE: False},
                         "if": {f"defined({PORTAL1_DEFINE})": True, f"!defined({PORTAL1_DEFINE})": False}}[word]
                if what in plain:
                    stack.append([True, plain[what] == portal1])
                    continue
                stack.append([False, True])
            elif stack and stack[-1][0] and word != "elif":
                if word == "else":
                    stack[-1][1] = not stack[-1][1]
                else:
                    stack.pop()
                continue
            elif stack and word == "endif":
                stack.pop()
        if line.strip() and all(wanted for _, wanted in stack):
            kept.append(line)
    return b"\n".join(kept)


def seen_by(folder, rel, data):
    """What of this file goes into the mod in `folder`: None when nothing does."""
    portal1 = folder == P1DIR.name
    if rel in NOT_BUILT or (not portal1 and rel.startswith("L4D2VR/portal1/")) or (portal1 and rel == "L4D2VR/hooks.cpp"):
        return None
    if rel.endswith((".cpp", ".h", ".c")) and rel.startswith(("L4D2VR/", "dxvk/")):
        return one_game(data, portal1)
    if rel == "L4D2VR/l4d2vr.vcxproj" and not portal1:           # the settings only the Portal build uses
        only_portal = rb"""Condition="'\$\(PortalGame\)'=='1'\""""
        data = re.sub(rb"<(PropertyGroup|ItemDefinitionGroup) " + only_portal + rb">.*?</\1>", b"", data, flags=re.S)
        data = re.sub(rb"<ClCompile [^>\n]*" + only_portal + rb"[^>\n]*/>", b"", data)
        data = data.replace(b""" Condition="'$(PortalGame)'!='1'\"""", b"")
        return b"\n".join(line.strip() for line in data.split(b"\n") if line.strip() and b"<!-- Portal 1 build" not in line)
    return data


def mod_files(folder):
    """The code and files a mod is made from. info.json and what a build writes are left out."""
    for top in (*MOD_SOURCES, folder):
        path = ROOT / top
        for f in [path] if path.is_file() else sorted(path.rglob("*")):
            rel = f.relative_to(ROOT)
            if (not f.is_file() or f.suffix.lower() in BUILD_OUTPUT_FILES
                    or BUILD_OUTPUT_DIRS & {part.lower() for part in rel.parts[:-1]}
                    # d3d9.dll is rebuilt every time, so its bytes differ even when the mod didn't change
                    or f.name.lower() in ("d3d9.dll", "desktop.ini", "thumbs.db")
                    # git's own pointer in a submodule, and the version files that info.json replaced
                    or f.name in (".git", "_.git", "mod_version.json", "version.json")
                    or rel.as_posix() == f"{folder}/info.json"):
                continue
            yield f


def snapshot():
    """{part: {file: code}} for the two mods and the launcher, as they are on disk now."""
    def code(data):
        return hashlib.sha256(data).hexdigest()[:16]

    def plain(f):
        data = f.read_bytes()
        return data if b"\0" in data else data.replace(b"\r\n", b"\n")      # text: line endings don't count

    parts = {}
    for folder in (MODDIR, P1DIR):
        files = parts[folder.name] = {}
        for f in mod_files(folder.name):
            rel = f.relative_to(ROOT).as_posix()
            data = seen_by(folder.name, rel, plain(f))
            if data is not None:
                files[rel] = code(data)
    parts["launcher"] = {f.relative_to(ROOT).as_posix(): code(content(ROOT, f)) for f in launcher_files(ROOT)}
    return parts


def last_record():
    """The record of the last release, {} before the first one. From the last commit, else from the disk."""
    path = ROOT / RECORD
    try:
        shown = subprocess.run(["git", "show", f"HEAD:./{RECORD}"], cwd=ROOT, capture_output=True, encoding="utf-8")
        if shown.returncode == 0:
            return json.loads(shown.stdout)
    except (OSError, ValueError):
        pass                                             # git is not installed, or the committed file is damaged
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def differences(old, new):
    """The files that differ between two snapshots of one part, each saying how."""
    return [f"{'added' if name not in old else 'removed' if name not in new else 'changed':8}{name}"
            for name in sorted(set(old) | set(new)) if old.get(name) != new.get(name)]


def launcher_changed_in_git():
    """Launcher files changed since the commit that last wrote the version. Only used before there is a record."""
    def git(*args):
        return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, encoding="utf-8").stdout.split("\n")
    try:
        last = git("log", "-1", "--format=%H", "--", "launcher/pvr/__init__.py")[0]
        if not last:
            return []
        names = git("diff", "--name-only", "--relative", last) + git("ls-files", "--others", "--exclude-standard")
    except OSError:
        return []                                        # git is not installed
    ours = {f.relative_to(ROOT).as_posix() for f in launcher_files(ROOT)}
    return sorted({n for n in names if n in ours and n != "launcher/pvr/__init__.py"})


def changes(record, now):
    """{part: changed files}. None for a part means there is nothing to compare with."""
    found = {}
    for part in now:
        if "files" in record.get(part, {}):
            found[part] = differences(record[part]["files"], now[part])
            continue
        fallback = launcher_changed_in_git() if part == "launcher" else changed_since_release(part)
        found[part] = [f"{'changed':8}{name}" for name in fallback] if fallback or has_history(part) else None
    return found


def has_history(part):
    """Whether git has a release of this part to compare with."""
    name = "launcher/pvr/__init__.py" if part == "launcher" else f"{part}/info.json"
    try:
        shown = subprocess.run(["git", "log", "-1", "--format=%H", "--", name], cwd=ROOT, capture_output=True,
                               encoding="utf-8")
    except OSError:
        return False
    return bool(shown.stdout.strip())


def listing(files):
    lines = [f"  {name}" for name in files[:SHOWN]]
    if len(files) > SHOWN:
        lines.append(f"  and {len(files) - SHOWN} more")
    return "\n".join(lines)


def fingerprint(root=ROOT):
    """A short code for the launcher's files. The version and the code itself don't count, nor do line endings."""
    digest = hashlib.sha256()
    for f in launcher_files(root):
        data = content(root, f)
        digest.update(f.relative_to(root).as_posix().encode() + b"\0" + str(len(data)).encode() + b"\0" + data)
    return digest.hexdigest()[:8]


def committed_build():
    """The launcher code in the last commit, "" if it has none."""
    name = INIT.relative_to(ROOT).as_posix()
    try:
        shown = subprocess.run(["git", "show", f"HEAD:./{name}"], cwd=ROOT, capture_output=True, encoding="utf-8")
        text = shown.stdout if shown.returncode == 0 else ""
    except OSError:
        text = ""
    if not text:
        print("WARNING: no git history; comparing the launcher with the last build on this PC.")
        text = INIT.read_text(encoding="utf-8")
    found = re.search(r'__build__ = "([^"]*)"', text)
    return found.group(1) if found else ""


def next_patch(version):
    major, minor, patch = check("Mod version", version).split(".")
    return f"{major}.{minor}.{int(patch) + 1}"


def ask_version(current, suggest, keep=None):
    """Enter takes `suggest`, K keeps `keep` (by default `current`), anything else is the version itself."""
    keep = keep or current
    print(f"  Current version: {current}")
    if suggest == keep:
        answer = input(f"  Enter = keep {keep}, or type a version: ").strip()
    else:
        answer = input(f"  Enter = {suggest}, K = keep {keep}, or type a version: ").strip()
    return keep if answer.lower() == "k" else answer.lstrip("vV") or suggest


def ask_project(current, released):
    """A release needs its own number, so the next one is suggested unless an earlier run already raised it."""
    print("\nProject:")
    return ask_version(released, current if current != released else next_patch(current), released)


def ask_note():
    return input("  Note (Enter = none): ").strip()


def ask_mod(label, number, before, files):
    """(version, note). `number` is in the file now, `before` was in the last release (None: never released).
    `files` changed since then; None when there is nothing to compare with."""
    print(f"\n{label} mod:", end="")
    if files:
        print(" files changed since the last release")
        print(listing(files))
    elif files is None:
        print(" no record of a release yet, so changes can't be listed (this build makes one)")
    else:
        print(" no changes")
    if before is None:
        print("  Not in a release yet.")
    elif number != before:
        print(f"  An earlier build already raised it from {before} to {number}.")
    suggest = next_patch(number) if files and number == before else number
    version = ask_version(before or number, suggest, number)
    return version, "" if version == before else ask_note()


def check(label, version):
    version = version.lstrip("vV")
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        sys.exit(f"{label} '{version}' is not valid. Use three numbers, like 5.5.0")
    return version


def description(portal2, before, portal1, before1, launcher_changed, build,
                note2="", note1="", launcher_note=""):
    """`before1` is None when Portal has not been in a release yet. A note is only shown for something that changed.
    The last line is hidden on GitHub and read by the launcher."""
    def line(label, state, note):
        return f"{label} - {state}" + (f" - {note}" if note and state != "unchanged" else "")

    state = "unchanged" if portal2 == before else "updated"
    state1 = "new" if before1 is None else "unchanged" if portal1 == before1 else "updated"
    return "\n".join((
        line(f"Portal 2 mod: {portal2}", state, note2),
        line(f"Portal 1 mod: {portal1}", state1, note1),
        "Launcher: " + ("updated" + (f" - {launcher_note}" if launcher_note else "") if launcher_changed
                        else "unchanged"),
        "",
        "Download PortalVRComplete.zip, unzip it and run portal_vr_complete.exe.",
        "",
        f"<!-- pvr launcher={build} portal2={portal2} portal1={portal1} -->"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", help="new project version, e.g. 5.5.0")
    ap.add_argument("--portal2", help="the Portal 2 mod's own version, e.g. 0.8.1")
    ap.add_argument("--portal1", help="the Portal mod's own version, e.g. 0.1.0")
    ap.add_argument("--portal2-note", help="what changed in the Portal 2 mod")
    ap.add_argument("--portal1-note", help="what changed in the Portal mod")
    ap.add_argument("--launcher-notes", help="what changed in the launcher")
    ap.add_argument("--force-launcher", action="store_true", help="make everyone reinstall the launcher")
    ap.add_argument("--skip-dll", action="store_true")
    ap.add_argument("--skip-tests", action="store_true")
    ap.add_argument("--skip-screenshots", action="store_true")
    args = ap.parse_args()

    text = INIT.read_bytes().decode()
    current = re.search(r'__version__ = "([^"]*)"', text).group(1)
    number = current_number(MODDIR)
    number1 = current_number(P1DIR)
    # what the last release had. Not from the files: an earlier run of this script already rewrote them
    record = last_record()
    released = record.get("version") or current
    before = record.get("modfiles", {}).get("version") or committed_info(MODDIR).get("version") or number
    before1 = record.get("modfiles_portal1", {}).get("version")
    if not before1:
        info1 = committed_info(P1DIR)
        before1 = (info1.get("version") or number1) if info1 else None             # None: never released
    interactive = not (args.version or args.portal2 or args.portal1) and sys.stdin.isatty()
    if args.force_launcher:
        REBUILD.write_text(f"{time.time_ns()}\n", encoding="utf-8")
    build = fingerprint()
    launcher_changed = build != (record.get("build") or committed_build())
    now = snapshot()                                     # before the build, so it only holds what went into it
    changed = changes(record, now)
    if interactive:
        args.version = ask_project(current, released)
        args.portal2, args.portal2_note = ask_mod("Portal 2", number, before, changed["modfiles"])
        args.portal1, args.portal1_note = ask_mod("Portal 1", number1, before1, changed["modfiles_portal1"])
        print("\nLauncher: " + ("changed since the last release" if launcher_changed else "no changes"))
        if launcher_changed:
            files = changed["launcher"]
            print(listing(files) if files else "  (the files can't be listed this time; this build records them)")
            args.launcher_notes = ask_note()
    version = check("Project version", args.version or current)
    portal2 = check("Portal 2 mod version", args.portal2 or number)
    portal1 = check("Portal 1 mod version", args.portal1 or number1)
    # launchers keep a game's old files when its number is the same, so a forgotten number hides the change
    warnings = []
    for label, folder, new, old in (("Portal 2", "modfiles", portal2, before),
                                    ("Portal 1", "modfiles_portal1", portal1, before1)):
        files = changed[folder] if new == old else []
        if files:
            warnings.append(f"WARNING: the {label} mod number is still {new}, but these changed: "
                            f"{', '.join(f[8:] for f in files[:5])}. Updating launchers will NOT install the change.")
    print(*warnings, sep="\n")

    text = re.sub(r'__version__ = "[^"]*"', f'__version__ = "{version}"', text)
    INIT.write_bytes(re.sub(r'__build__ = "[^"]*"', f'__build__ = "{build}"', text).encode())
    for folder, mod in ((MODDIR, portal2), (P1DIR, portal1)):
        (folder / "info.json").write_text(json.dumps({"tag": f"v{version}", "version": mod}), encoding="utf-8")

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

    # only now, so a build that failed still counts its changes next time
    (ROOT / RECORD).write_text(json.dumps({
        "version": version, "build": build,
        "launcher": {"files": now["launcher"]},
        "modfiles": {"version": portal2, "files": now["modfiles"]},
        "modfiles_portal1": {"version": portal1, "files": now["modfiles_portal1"]},
    }, indent=1) + "\n", encoding="utf-8")

    tag = f"launcher-v{version}-mod-v{version}"
    page = f"https://github.com/{repo()}/releases/new?" + urllib.parse.urlencode({
        "tag": tag, "title": f"Portal VR Complete {version}",
        "body": description(portal2, before, portal1, before1, launcher_changed, build, args.portal2_note,
                            args.portal1_note, args.launcher_notes)})
    print(f"\nReady: {out / 'PortalVRComplete.zip'}\nDrag that file onto the release page and press Publish release.\nCommit info.json in modfiles/ and modfiles_portal1/, launcher/pvr/__init__.py, {RECORD}, launcher/rebuild.txt if there is one, and imgs/ if the screenshots changed.\n{page}")
    print(*warnings, sep="\n")                          # again: the first time has scrolled away
    if os.name == "nt":
        os.startfile(out)
        webbrowser.open(page)


if __name__ == "__main__":
    main()
