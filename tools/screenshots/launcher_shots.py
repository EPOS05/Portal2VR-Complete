"""Every launcher screen, rendered with the real window code and a fake core (nothing on your PC is read or changed).
Uses the launcher's own window painter, so no screen grabbing. Needs a desktop session."""
import json
import threading
import time
from collections import deque
from pathlib import Path
from types import SimpleNamespace


def render(repo: Path, out: Path, scale: float) -> list:
    import sys
    sys.path.insert(0, str(repo / "launcher"))
    import tkinter as tk
    from pvr import __version__
    from pvr.components import read_mod_version
    from pvr.core import LogLine
    from pvr.games import PORTAL1, PORTAL2
    from pvr.installer import ModState, ModStatus
    from pvr.settings import Settings
    from pvr.ui import raster, window

    if raster is None or window.raster is None:
        raise RuntimeError("Pillow is required")

    # two numbers: the release the files came from (info.json) and the mod's own, which is the one shown
    mod_dir = repo / "modfiles"
    release = json.loads((mod_dir / "info.json").read_text(encoding="utf-8"))["tag"]
    number = read_mod_version(mod_dir)
    if not number:
        raise RuntimeError("no version in modfiles/info.json")
    major, minor, _patch = __version__.split(".")
    newer = f"{major}.{int(minor) + 1}.0"     # a made-up next release, for the update picture

    class FakeCore:
        def __init__(self, state=ModState.INSTALLED, game=True, missing=(), update=False, busy=None, running=False,
                     steamvr=True, log="Ready to play.", current=PORTAL2):
            self.game = current
            self.state, self.missing, self.update, self.busy = state, list(missing), update, busy
            self.game_dir = Path(r"C:\Program Files (x86)\Steam\steamapps\common") / current.install_dir if game else None
            self.settings = Settings()
            self.procs = {"steam": True, "steamvr": steamvr, current.key: running}
            self.checking, self.update_error = False, None
            self.progress, self.progress_text = (0.62, "Downloading the VR mod... 62%") if busy else (None, "")
            self.latest_launcher = None
            self.latest_release = SimpleNamespace(tag="v" + newer) if update else None
            self.log_lines = deque([LogLine(time.mktime((2026, 12, 28, 19, 2, 0, 0, 0, -1)), "ok", log)])
            self.log_version, self._lock = 1, threading.RLock()

        def source_dir(self, game=None):
            return repo / (game or self.game).mod_folder

        def source_version(self, game=None):
            return release

        def status(self, force=False):
            installed = self.state not in (ModState.NOT_INSTALLED, ModState.NO_GAME)
            shown = number if self.game == PORTAL2 else read_mod_version(repo / self.game.mod_folder)
            return ModStatus(self.state, release if installed else None, release, self.missing,
                             installed_mod=shown if installed else "", source_mod=shown)

        def update_available(self):
            return self.update

        def launcher_update_available(self):
            return False

        def shown_version(self):
            return __version__

        def launch_options(self):
            return self.settings.launch_options

        def launch_mode_key(self, game=None):
            game = game or self.game
            return "launch_mode" if game == PORTAL2 else f"launch_mode_{game.key}"

        def path_of(self, game):
            return str(self.game_dir or "")

        def mod_in_game(self):
            return self.state in (ModState.INSTALLED, ModState.DISABLED, ModState.NEEDS_UPDATE)

        def install_action(self):
            if self.state == ModState.NOT_INSTALLED:
                return "install", "Install VR mod"
            if self.state == ModState.NEEDS_UPDATE and self.missing:
                return "repair", "Repair VR mod"
            return None

        def unrecognised(self, game=None):
            return False

        def replace_action(self):
            return None

        def update_action(self):
            return ("update_files", "Update") if self.update else None

        def shutdown(self):
            pass

    scenes = {
        "ready": {},
        "portal1": dict(current=PORTAL1),
        "not-installed": dict(state=ModState.NOT_INSTALLED, log="Portal 2 found."),
        "no-game": dict(state=ModState.NO_GAME, game=False, steamvr=False, log="Portal 2 was not found."),
        "mod-off": dict(state=ModState.DISABLED, log="VR mod switched off."),
        "needs-repair": dict(state=ModState.NEEDS_UPDATE, missing=["bin/d3d9.dll"], log="Some mod files are missing."),
        "update-available": dict(update=True, log=f"Mod update available in release {newer} (your mod: {number})."),
        "downloading": dict(state=ModState.NOT_INSTALLED, busy="Downloading", log="Downloading the VR mod..."),
        "game-running": dict(running=True, log="Launching Portal 2 in VR..."),
    }
    jobs = [(name, kwargs, None) for name, kwargs in scenes.items()]
    jobs += [("advanced", {}, window.AdvancedScreen), ("remove", {}, window.RemoveScreen)]

    # the window works out its size from the display's DPI; pretend it is `scale` x for sharp pictures
    real_fpixels = tk.Misc.winfo_fpixels
    tk.Misc.winfo_fpixels = lambda self, d: 96.0 * scale if d == "1i" else real_fpixels(self, d)
    window.enable_dpi_awareness()
    made = []
    try:
        for name, kwargs, screen_class in jobs:
            win = window.LauncherWindow(FakeCore(**kwargs))
            win.root.maxsize(4000, 4000)     # at 1.5x the window can be taller than the display
            try:
                win.root.update()
                win.refresh()               # again, now that the progress bar has its width
                if screen_class:
                    screen = screen_class(win)
                    screen.place(x=0, y=0, relwidth=1, relheight=1)
                    win.root.update()
                win.root.update()
                path = out / f"launcher-{name}.png"
                raster.picture(win.root).save(path)
                made.append(path)
                print("  " + path.name)
            finally:
                win.root.destroy()
                window._PLATES.clear()
                raster._MADE.clear()
    finally:
        tk.Misc.winfo_fpixels = real_fpixels
    return made
