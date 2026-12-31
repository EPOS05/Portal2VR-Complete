# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Where things live on disk.

* app_dir()       - folder of the exe (or of the source checkout's launcher/)
* resource_dir()  - bundled read-only resources (PyInstaller's temp dir when frozen)
* data_dir()      - everything the project writes: settings, logs, downloaded mod files

RULE: data_dir() is always the `data` folder next to the exe (running from source: launcher/data, which git ignores).
There is no fallback to %APPDATA% or any other per-user folder, so deleting the launcher's folder removes everything
it wrote and two copies never share files.
"""
from __future__ import annotations

import sys
from pathlib import Path

from . import checksums


def app_dir() -> Path:
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parent.parent


def resource_dir() -> Path:
    meipass = getattr(sys, "_MEIPASS", None)
    return Path(meipass) if meipass else app_dir()


def writable(folder: Path) -> bool:
    try:
        folder.mkdir(parents=True, exist_ok=True)
        probe = folder / ".write_test"
        probe.write_text("x")
        probe.unlink()
        return True
    except OSError:
        return False


def data_dir() -> Path:
    """Raises OSError when it can't be made (a read-only folder): main.py tells the user to move the launcher."""
    folder = app_dir() / "data"
    folder.mkdir(parents=True, exist_ok=True)
    return folder


def bundled_mod_dir() -> Path:
    """Mod files that come with the launcher: data/modfiles in a build, the shared modfiles/ folder in the repository."""
    if getattr(sys, "frozen", False):
        return app_dir() / "data" / "modfiles"
    return app_dir().parent / "modfiles"


# Folders of other games this launcher needs, e.g. ("modfiles_portal1",). modfiles (Portal 2) is handled on its own.
EXTRA_MOD_FOLDERS: tuple = ("modfiles_portal1",)


def _mod_places() -> dict:
    """Where each needed folder can be: downloaded, or bundled with the launcher."""
    places = {"modfiles": (downloaded_mod_dir(), bundled_mod_dir())}
    for n in EXTRA_MOD_FOLDERS:
        places[n] = (data_dir() / n, bundled_mod_dir().parent / n)
    return places


def missing_mod_folders() -> list:
    """Needed folders with no whole copy, neither downloaded nor bundled with the launcher."""
    return [n for n, dirs in _mod_places().items() if not any(checksums.usable(d) for d in dirs)]


def damaged_mod_folders() -> list:
    """The missing ones that are there but broken: a copy still has its checksums.json, or should have one."""
    places = _mod_places()
    return [n for n in missing_mod_folders() if any((d / checksums.FILE).is_file() or checksums.expected(d) for d in places[n])]


def downloaded_mod_dir() -> Path:
    """Where 'Update mod files' puts them. In a build this is the same folder as above."""
    return data_dir() / "modfiles"


def resource(*parts: str) -> Path:
    """Locate a bundled resource (icon, fonts...), checking app dir then bundle."""
    for root in (resource_dir(), app_dir(), app_dir().parent):
        p = root.joinpath(*parts)
        if p.exists():
            return p
    return resource_dir().joinpath(*parts)
