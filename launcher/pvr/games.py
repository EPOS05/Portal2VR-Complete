# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""What differs between the games the launcher installs into. Everything else treats them alike."""
from __future__ import annotations

from dataclasses import dataclass
from typing import Tuple


@dataclass(frozen=True)
class Game:
    key: str                        # also the name in procs.snapshot() and settings
    name: str
    appid: str
    exe: str                        # in the game folder
    content_dir: str                # the folder beside it that tells this game apart
    mod_folder: str                 # the mod's files, next to the launcher (data/) or in the repository
    install_dir: str                # Steam's usual folder name
    exe_args: str = ""              # needed when the exe is started directly


PORTAL2 = Game("portal2", "Portal 2", "620", "portal2.exe", "portal2", "modfiles", "Portal 2")
# Portal runs on the shared Source exe, which has to be told which game to load
PORTAL1 = Game("portal1", "Portal", "400", "hl2.exe", "portal", "modfiles_portal1", "Portal", "-steam -game portal")

GAMES: Tuple[Game, ...] = (PORTAL2, PORTAL1)


def by_key(key: str) -> Game:
    """Portal 2 for anything unknown, so an odd settings file never breaks the launcher."""
    return next((g for g in GAMES if g.key == key), PORTAL2)
