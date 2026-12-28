#!/usr/bin/env python3
"""Delete build leftovers: whatever .gitignore ignores, except your own settings. Tracked files are never touched.

    python tools/clean.py              show what would go, then ask
    python tools/clean.py --yes        don't ask
    python tools/clean.py --release    also delete release/ (the zip you upload)
"""
import argparse
import os
import shutil
import stat
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# ignored by git, but yours rather than build output
KEEP_FOLDERS = {".vs", ".vscode", ".idea", ".venv", "venv"}
KEEP_SUFFIXES = (".user", ".suo", ".code-workspace")
KEEP_PATHS = ("launcher/data",)          # settings and logs of a launcher run from source


def git(*args) -> str:
    return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, check=True, encoding="utf-8").stdout


def keep(name: str, release: bool) -> bool:
    path = name.rstrip("/")
    if not release and (path == "release" or path.startswith("release/")):
        return True
    if any(path == p or path.startswith(p + "/") for p in KEEP_PATHS):
        return True
    return bool(KEEP_FOLDERS & set(path.split("/"))) or path.endswith(KEEP_SUFFIXES)


def writable_then_retry(func, path, _info):
    os.chmod(path, stat.S_IWRITE)        # Windows refuses to delete read-only files
    func(path)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--yes", action="store_true")
    ap.add_argument("--release", action="store_true")
    args = ap.parse_args()
    try:
        ignored = git("ls-files", "-z", "--others", "--ignored", "--exclude-standard", "--directory")
    except (OSError, subprocess.CalledProcessError):
        sys.exit("This needs git, and has to run inside a clone of the repository.")

    doomed = [n for n in ignored.split("\0") if n and not keep(n, args.release)]
    if not doomed:
        print("No build leftovers.")
    else:
        print("\n".join("  " + n for n in doomed))
        if args.yes or input(f"\nDelete these {len(doomed)} items? [y/N] ").strip().lower() == "y":
            for name in doomed:
                path = ROOT / name.rstrip("/")
                if path.is_dir() and not path.is_symlink():
                    shutil.rmtree(path, onerror=writable_then_retry)
                else:
                    path.unlink(missing_ok=True)
            print("Deleted.")
        else:
            print("Nothing deleted.")

    # the build also changes tracked files (versions, d3d9.dll, screenshots): show them, leave them to you
    left = git("status", "--short")
    if left:
        print("\nStill different from the last commit (not touched):\n" + left.rstrip())


if __name__ == "__main__":
    main()
