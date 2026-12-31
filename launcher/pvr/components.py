# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Each mod's own version number, for showing to people.

A mod folder from a release holds info.json, for example {"tag": "v6.1.0", "version": "0.8.2", "checksums": true}:
the release these files came from (used to find updates), the mod's own number (shown to people) and whether
there is a list.
"""
from __future__ import annotations

from pathlib import Path

from . import checksums


def read_mod_version(mod_dir: Path) -> str:
    """The mod's own number, or "" if info.json has none."""
    return str(checksums.read_info(mod_dir).get("version") or "")
