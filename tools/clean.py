#!/usr/bin/env python3
"""Clean up the repository. Lists everything first and asks. Needs git installed, but no network.

    python tools/clean.py            menu
    python tools/clean.py --reset    also undo all changes (needs the .git folder)
    python tools/clean.py --yes      delete ignored files without asking

1. Delete ignored files: whatever the .gitignore files ignore, your own settings included.
2. Also undo all changes: back to your last commit, like a fresh clone. Needs the .git folder.
"""
import argparse
import os
import shutil
import stat
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def git(*args) -> str:
    return subprocess.run(["git", "-c", "core.quotepath=false", *args], cwd=ROOT, capture_output=True, check=True,
                          encoding="utf-8", errors="replace").stdout


def submodules() -> list:
    lines = git("submodule", "status", "--recursive").splitlines()
    return [line[1:].split()[1] for line in lines if line[0] != "-"]      # "-" = not downloaded


def size(path: Path) -> int:
    if path.is_symlink() or not path.is_dir():
        return path.lstat().st_size if os.path.lexists(path) else 0
    return sum(os.lstat(os.path.join(folder, f)).st_size for folder, _, files in os.walk(path) for f in files)


def survey(repos) -> tuple:
    """(files and folders to delete, changes to undo) in the repository and its submodules."""
    extra, changed = [], []
    for repo in repos:
        prefix = f"{repo}/" if repo else ""
        where = ("-C", repo) if repo else ()
        for line in git(*where, "clean", "-ffdxn").splitlines():
            if line.startswith("Would remove "):
                extra.append(prefix + line[len("Would remove "):])
        for line in git(*where, "status", "--porcelain", "--untracked-files=no").splitlines():
            changed.append(f"{line[:2]} {prefix}{line[3:]}")
    return extra, changed


def ignored_files(has_git: bool) -> list:
    """What the .gitignore files ignore. Without a .git folder, git reads the rules through an empty throwaway one."""
    command = ["-c", "core.excludesFile=", "ls-files", "-z", "--others", "--ignored", "--exclude-standard", "--directory"]
    if has_git:                     # committed files are safe even if a rule matches them
        found = [n for n in git(*command).split("\0") if n]
        for sub in submodules():
            found += [f"{sub}/{n}" for n in git("-C", sub, *command).split("\0") if n]
        return found
    with tempfile.TemporaryDirectory() as empty:
        git("init", "-q", "--bare", empty)
        out = git(f"--git-dir={empty}", f"--work-tree={ROOT}", "-c", "core.bare=false", *command)
    return [n for n in out.split("\0") if n]


def confirm(yes: bool) -> bool:
    if yes or input("\nThis cannot be undone. Type yes to continue: ").strip().lower() == "yes":
        return True
    print("Nothing changed.")
    return False


def show(names) -> None:
    print("Will be DELETED:")
    for name in names:
        print(f"  {size(ROOT / name) / 1e6:9.1f} MB  {name}")


def writable_then_retry(func, path, _info):
    os.chmod(path, stat.S_IWRITE)        # Windows refuses to delete read-only files
    func(path)


def delete_ignored(has_git: bool, yes: bool) -> None:
    doomed = ignored_files(has_git)
    if not doomed:
        print("No ignored files.")
        return
    show(doomed)
    if not confirm(yes):
        return
    failed = False
    for name in doomed:
        path = ROOT / name.rstrip("/")
        try:
            if path.is_dir() and not path.is_symlink():
                shutil.rmtree(path, onerror=writable_then_retry)
            else:
                path.unlink(missing_ok=True)
        except OSError as exc:          # e.g. Visual Studio still has .vs open
            failed = True
            print(f"  could not delete {name}: {exc}")
    if failed:
        sys.exit(1)
    print("Ignored files deleted. Edits and other new files were left as they are.")


def reset(yes: bool) -> None:
    subs = submodules()
    extra, changed = survey(["", *subs])
    if not extra and not changed:
        print("Already clean.")
        return
    if extra:
        show(extra)
    if changed:
        print("\nUncommitted changes that will be UNDONE:\n" + "\n".join("  " + c for c in changed))
    if not confirm(yes):
        return

    failed = False
    commands = [(("-C", r) if r else ()) + c for r in ["", *subs] for c in (("reset", "--hard", "-q"), ("clean", "-ffdxq"))]
    if subs:
        commands.append(("submodule", "update", "--recursive", "--no-fetch"))       # works offline
    for command in commands:
        try:
            git(*command)
        except subprocess.CalledProcessError as exc:
            failed = True
            print(exc.stderr.strip())
    extra, changed = survey(["", *subs])
    if failed or extra or changed:
        print("\nNot everything could be cleaned. Close Visual Studio and the launcher, then run this again:")
        print("\n".join("  " + n for n in extra + changed))
        sys.exit(1)
    print("Clean: same files as a fresh clone of your last commit.")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--reset", action="store_true", help="also undo all changes (needs the .git folder)")
    ap.add_argument("--yes", action="store_true")
    args = ap.parse_args()
    has_git = (ROOT / ".git").exists()
    undo = args.reset
    if not args.reset and not args.yes:
        missing = "" if has_git else ": not found"
        print("1. Delete ignored files")
        print(f"2. Delete them and undo all changes, back to your last commit (Requires the .git folder{missing})")
        choice = input("\nChoose 1 or 2 (Enter = quit): ").strip()
        if choice not in ("1", "2"):
            print("Nothing changed.")
            return
        undo = choice == "2"
    if undo and not has_git:
        sys.exit("Undoing changes needs the .git folder, and there is none here.")
    try:
        if undo:
            reset(args.yes)
        else:
            delete_ignored(has_git, args.yes)
    except (OSError, subprocess.CalledProcessError) as exc:
        sys.exit(f"Could not run git: {getattr(exc, 'stderr', None) or exc}")


if __name__ == "__main__":
    main()
