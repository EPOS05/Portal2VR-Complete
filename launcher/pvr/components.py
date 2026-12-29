# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Each mod's own version number, for showing to people.

A mod folder holds two files:
  version.json      which release these files came from, e.g. {"tag": "v5.5.0"}. Used to find updates.
  mod_version.json  the mod's own number, e.g. {"version": "0.8.1"}. Only shown to people.
"""
from __future__ import annotations

import json
from pathlib import Path
from typing import Optional

from .updater import version_key

FILE = "mod_version.json"
FIRST_PROJECT_VERSION = "5.5.0"     # before this, the tag in version.json was the mod's own number


def read_mod_version(mod_dir: Path) -> str:
    """The number in mod_version.json, or "" without a readable one."""
    try:
        return str(json.loads((Path(mod_dir) / FILE).read_text(encoding="utf-8"))["version"])
    except (OSError, ValueError, KeyError, TypeError):
        return ""


def mod_label(tag: Optional[str], number: str = "") -> str:
    """The mod's version to show. `number` comes from mod_version.json; `tag` from version.json covers old files."""
    if number:
        return number
    version = (tag or "").lstrip("vV")
    return version if version and version_key(version) < version_key(FIRST_PROJECT_VERSION) else ""
