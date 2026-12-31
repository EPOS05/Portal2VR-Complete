# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""checksums.json: what a mod folder should hold, so a damaged or partly missing copy is noticed.

Written when the launcher is built (build.spec) into the shipped mod folders, next to info.json. It only answers
"is this copy whole?". Whether a mod changed is still decided by its mod number: a rebuilt DLL differs even when
its code does not. A folder that never had the file (an older release, or the repository) counts as whole.
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Iterator, List, Optional

from .fsutil import HashCache

FILE = "checksums.json"
INFO = "info.json"      # the release tag, the mod's own number and whether there is a list
INFO_FILES = (INFO, FILE)     # not game files, at the top of a mod folder
# only have to be there: settings someone may edit, and a cache that gets regenerated
PRESENCE_ONLY = {"vr/config.txt", "portal2_dlc3/maps/soundcache/_master.cache"}

# what Windows or a file manager leaves behind; never part of a mod
CLUTTER = {"desktop.ini", "thumbs.db"}
_HIDDEN = 0x2                   # Windows' "hidden" file attribute

_cache = HashCache()


def mod_files(folder: Path) -> Iterator[Path]:
    """The files that make up the mod: no information files, Windows clutter or hidden files."""
    folder = Path(folder)
    for p in folder.rglob("*"):
        if not p.is_file() or p.relative_to(folder).as_posix() in INFO_FILES or p.name.lower() in CLUTTER:
            continue
        if any(part.startswith(".") for part in p.relative_to(folder).parts):
            continue
        if getattr(p.stat(), "st_file_attributes", 0) & _HIDDEN:
            continue
        yield p


def read_info(folder: Path) -> dict:
    """What a mod folder says about itself, {} without a readable info.json."""
    try:
        return dict(json.loads((Path(folder) / INFO).read_text(encoding="utf-8")))
    except (OSError, ValueError, TypeError):
        return {}


def write_info(folder: Path, info: dict) -> None:
    (Path(folder) / INFO).write_text(json.dumps(info), encoding="utf-8")


def write(folder: Path) -> None:
    folder = Path(folder)
    files = {p.relative_to(folder).as_posix(): _cache.sha256(p) for p in sorted(mod_files(folder))}
    (folder / FILE).write_text(json.dumps(files, indent=1), encoding="utf-8")
    write_info(folder, {**read_info(folder), "checksums": True})     # so deleting the list is noticed too


def expected(folder: Path) -> bool:
    """Was this folder shipped with a list? False without a readable information file."""
    return bool(read_info(folder).get("checksums"))


def released(folder: Path) -> bool:
    """A mod folder from a release: it has the list, or says it should have one."""
    return (Path(folder) / FILE).is_file() or expected(folder)


def listed(folder: Path) -> Optional[set]:
    """The files the list names, or None without a readable list."""
    try:
        return set(dict(json.loads((Path(folder) / FILE).read_text(encoding="utf-8"))))
    except (OSError, ValueError, TypeError):
        return None


def damaged(folder: Path, hashes: Optional[HashCache] = None) -> List[str]:
    """The listed files that are missing or differ. An unreadable list counts as damage too."""
    folder, hashes = Path(folder), hashes or _cache
    path = folder / FILE
    if not path.is_file():
        return [FILE] if expected(folder) else []
    if not read_info(folder):       # a release always ships both: without this one the version is unknown
        return [INFO]
    try:
        listed = dict(json.loads(path.read_text(encoding="utf-8")))
    except (OSError, ValueError, TypeError):
        return [FILE]
    bad = []
    for rel, digest in listed.items():
        file = folder / rel
        try:
            if not file.is_file() or (rel.lower() not in PRESENCE_ONLY and hashes.sha256(file) != digest):
                bad.append(rel)
        except OSError:                      # locked or blocked, e.g. by antivirus
            bad.append(rel)
    return bad


def has_mod(folder: Path) -> bool:
    """Is there anything to install? Any file counts, so a mod needs no particular DLL."""
    return any(mod_files(folder))


def own_mod(folder: Path) -> bool:
    """Files without any of our information files: someone's own mod. Updates leave it alone."""
    return has_mod(folder) and not any((Path(folder) / n).is_file() for n in INFO_FILES)


def usable(folder: Path) -> bool:
    return has_mod(folder) and not damaged(folder)
