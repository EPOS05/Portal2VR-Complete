# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""UI-independent brain of the launcher.

The window drives this class and simply *polls* its public state (busy / progress / log / procs / status).
That keeps all threading in one place: long jobs run through `start_task`, everything else is quick.

What the launcher is for: installing the VR mod, and starting the chosen game (Portal 2 or Portal) either *in VR* or *normally*. The mod
replaces game files, so "normally" means switching those files off first (installer.set_enabled) - launching does
that automatically. VR settings live inside the game now (pause menu), not here.
"""
from __future__ import annotations

import logging
import logging.handlers
import os
import shlex
import threading
import time
import urllib.parse
from collections import deque
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Deque, Dict, Optional, Tuple

from . import __build__, __version__, checksums, paths, procs, selfupdate, steam
from .components import read_mod_version
from .fsutil import HashCache
from .games import GAMES, PORTAL1, PORTAL2, Game, by_key
from .installer import MANIFEST, InstallError, Installer, ModState, ModStatus
from .settings import DEFAULT_LAUNCH_OPTIONS, Settings
from .updater import (LAUNCHER_TAG_PREFIX, ReleaseInfo, UnexpectedLayout, UpdateError, download_and_stage, fetch_bundle, mark_checked, read_checked, read_version,
                      version_key)

log = logging.getLogger("pvr.core")


@dataclass
class LogLine:
    ts: float
    level: str       # info | ok | warn | error
    text: str


def setup_file_logging(name: str = "launcher.log") -> None:
    root = logging.getLogger("pvr")
    if any(isinstance(h, logging.handlers.RotatingFileHandler) for h in root.handlers):
        return
    root.setLevel(logging.DEBUG)
    try:
        handler = logging.handlers.RotatingFileHandler(
            paths.data_dir() / name, maxBytes=512_000, backupCount=2, encoding="utf-8", delay=True)
        handler.setFormatter(logging.Formatter("%(asctime)s %(levelname)s %(name)s: %(message)s"))
        root.addHandler(handler)
    except OSError:
        pass
    logging.raiseExceptions = False


class LauncherCore:
    def __init__(self, log_name: str = "launcher.log") -> None:
        setup_file_logging(log_name)
        self.settings, warning = Settings.load()
        self.hashes = HashCache()
        self._lock = threading.RLock()

        # observable state ---------------------------------------------------
        self.log_lines: Deque[LogLine] = deque(maxlen=500)
        self.log_version = 0
        self.busy: Optional[str] = None
        self.checking = False                       # looking for updates, beside (never instead of) a task
        self.progress: Optional[float] = None       # 0..1, None = idle / indeterminate
        self.progress_text = ""
        self.procs: Dict[str, bool] = {"steam": False, "steamvr": False, "portal2": False, "portal1": False}
        self.latest_release: Optional[ReleaseInfo] = None
        self.latest_launcher: Optional[ReleaseInfo] = None
        self.update_error: Optional[str] = None
        self.restart_requested = False          # the window closes so the launcher can be replaced
        self.manual_update_page: Optional[str] = None
        self.cancel_event = threading.Event()

        self._status_cache: Tuple[float, Optional[ModStatus]] = (0.0, None)
        self._monitor: Optional[threading.Thread] = None
        self._monitor_stop = threading.Event()

        if warning:
            self.log(warning, "warn")
        for game in GAMES:
            if not self.path_of(game):
                found = self._find(game)
                if found:
                    setattr(self.settings, f"{game.key}_path", str(found))
                    self.settings.save()
                    self.log(f"Found {game.name} automatically: {found}", "ok")
        if not self.settings.portal2_path and self.settings.portal1_path:      # only Portal here: start on it
            self.update_setting("game", PORTAL1.key)
        self._warn_unrecognised()           # also when updates aren't checked at start

    # ------------------------------------------------------------------ logging
    def log(self, text: str, level: str = "info") -> None:
        with self._lock:
            self.log_lines.append(LogLine(time.time(), level, text))
            self.log_version += 1
        {"error": log.error, "warn": log.warning}.get(level, log.info)(text)

    def last_message(self, max_age: float = 1e9) -> Optional[LogLine]:
        with self._lock:
            if self.log_lines and time.time() - self.log_lines[-1].ts <= max_age:
                return self.log_lines[-1]
        return None

    def _progress(self, frac: Optional[float], text: str = "") -> None:
        self.progress, self.progress_text = frac, text

    # ------------------------------------------------------------------ which game
    @property
    def game(self) -> Game:
        return by_key(self.settings.game)

    def select_game(self, key: str) -> None:
        if self.busy or by_key(key) == self.game:
            return
        self.update_setting("game", by_key(key).key)
        self.invalidate_status()

    @staticmethod
    def _find(game: Game) -> Optional[Path]:
        return steam.find_portal2() if game == PORTAL2 else steam.find_game(game)

    # ------------------------------------------------------------------ paths / source
    def path_of(self, game: Game) -> str:
        return getattr(self.settings, f"{game.key}_path")

    @property
    def game_dir(self) -> Optional[Path]:
        p = self.path_of(self.game)
        return Path(p) if p else None

    def source_dir(self, game: Optional[Game] = None) -> Path:
        """Newest of: the downloaded mod files vs. the ones that came with the launcher."""
        folder = (game or self.game).mod_folder
        if folder == PORTAL2.mod_folder:
            bundled, downloaded = paths.bundled_mod_dir(), paths.downloaded_mod_dir()
        else:                                             # the other games sit beside Portal 2's
            bundled, downloaded = paths.bundled_mod_dir().parent / folder, paths.data_dir() / folder
        if checksums.own_mod(downloaded):                 # your own mod beats the one that came along
            return downloaded
        whole = [d for d in (downloaded, bundled) if checksums.usable(d)]     # a damaged copy loses to a whole one
        if len(whole) == 2:
            if version_key(read_version(bundled)) > version_key(read_version(downloaded)):
                return bundled
            return downloaded
        if whole:
            return whole[0]
        return downloaded if checksums.has_mod(downloaded) else bundled

    def source_version(self, game: Optional[Game] = None) -> Optional[str]:
        return read_version(self.source_dir(game))

    def installer(self, game: Optional[Game] = None) -> Optional[Installer]:
        game = game or self.game
        path = self.path_of(game)
        if not path:
            return None
        return Installer(self.source_dir(game), Path(path), hashes=self.hashes, game_name=game.name,
                         backup_name="config_backup" if game == PORTAL2 else f"config_backup_{game.key}")

    def status(self, force: bool = False) -> ModStatus:
        now = time.monotonic()
        ts, cached = self._status_cache
        if not force and cached is not None and now - ts < 1.5:
            return cached
        inst = self.installer()
        st = inst.status() if inst else ModStatus(ModState.NO_GAME)
        self._status_cache = (now, st)
        return st

    def invalidate_status(self) -> None:
        self._status_cache = (0.0, None)

    def mod_in_game(self, game: Optional[Game] = None) -> bool:
        """Is the mod in the game's folder (switched on or off)? Its files must not be updated then."""
        game = game or self.game
        inst = self.installer(game)
        if inst is None:
            return False
        state = self.status().state if game == self.game else inst.status().state
        if state == ModState.NO_SOURCE:          # status can't compare files, but the game folder remembers
            return (inst.game / MANIFEST).is_file()
        return state in (ModState.INSTALLED, ModState.DISABLED, ModState.NEEDS_UPDATE)

    def update_available(self) -> bool:
        rel = self.latest_release
        if not rel:
            return False
        # any game behind counts; a game whose files are missing or damaged is offered on its own tab instead
        broken = paths.missing_mod_folders()
        here = [g for g in GAMES if g.mod_folder not in broken and checksums.has_mod(self.source_dir(g))
                and not checksums.own_mod(self.source_dir(g))]
        # a release already tried that had nothing for a game is not offered again
        # the release says which mod numbers it has: the same number as here is nothing to download
        return any(version_key(rel.tag) > max(version_key(self.source_version(g)),
                                              version_key(read_checked(self.source_dir(g))))
                   and (not rel.line.get(g.key) or rel.line[g.key] != read_mod_version(self.source_dir(g)))
                   for g in here)

    def launcher_update_available(self) -> bool:
        rel = self.latest_launcher
        return bool(rel and version_key(self._number(rel)) > version_key(__version__) and not self._same_launcher(rel))

    @staticmethod
    def _number(rel: ReleaseInfo) -> str:
        tag = rel.tag
        return tag[len(LAUNCHER_TAG_PREFIX):] if tag.lower().startswith(LAUNCHER_TAG_PREFIX) else tag

    @staticmethod
    def _same_launcher(rel: ReleaseInfo) -> bool:
        return bool(__build__) and rel.line.get("launcher") == __build__

    def shown_version(self) -> str:
        """This launcher's version, or that of a newer release which carried this very launcher."""
        seen = self.settings.seen_version
        if __build__ and self.settings.seen_build == __build__ and version_key(seen) > version_key(__version__):
            return seen
        return __version__

    def _remember_version(self) -> None:
        rel = self.latest_launcher
        if not (rel and self._same_launcher(rel)):
            return
        number = self._number(rel).split("-mod-")[0].lstrip("vV")
        if version_key(number) > version_key(self.shown_version()):
            self.settings.seen_version, self.settings.seen_build = number, __build__
            self.settings.save()

    # ------------------------------------------------------------------ game folder
    def set_game_path(self, path: str) -> Tuple[bool, str]:
        game = self.game
        folder = steam.normalize_game_dir(path, game)
        if folder is None:
            msg = f"That doesn't look like a {game.name} folder ({game.exe} not found)."
            self.log(msg, "warn")
            return False, msg
        self.update_setting(f"{game.key}_path", str(folder))
        self.invalidate_status()
        self.log(f"{game.name} folder set to {folder}", "ok")
        return True, str(folder)

    def detect_game(self) -> bool:
        found = self._find(self.game)
        if not found:
            self.log(f"Could not find {self.game.name} automatically - choose the folder manually.", "warn")
            return False
        return self.set_game_path(str(found))[0]

    # ------------------------------------------------------------------ process monitor
    def refresh_procs(self) -> Dict[str, bool]:
        self.procs = procs.snapshot(self.settings.portal1_path)
        return self.procs

    def start_monitor(self, interval: float = 3.0) -> None:
        if self._monitor and self._monitor.is_alive():
            return
        self._monitor_stop.clear()

        def loop() -> None:
            while not self._monitor_stop.is_set():
                self.refresh_procs()
                self._monitor_stop.wait(interval)

        self._monitor = threading.Thread(target=loop, name="pvr-monitor", daemon=True)
        self._monitor.start()

    def stop_monitor(self) -> None:
        self._monitor_stop.set()

    # ------------------------------------------------------------------ tasks
    def start_task(self, name: str, fn: Callable[[], None], on_done: Optional[Callable[[], None]] = None) -> bool:
        with self._lock:
            if self.busy:
                self.log(f"Please wait - {self.busy} is still running.", "warn")
                return False
            self.busy = name
            self.cancel_event.clear()
            self._progress(None, name)

        def runner() -> None:
            try:
                fn()
            except (InstallError, UpdateError) as exc:
                self.log(str(exc), "error")
            except Exception as exc:  # unexpected: keep the app alive, details go to the log file
                log.exception("Unhandled error in task %s", name)
                self.log(f"Unexpected error: {exc}", "error")
            finally:
                self.invalidate_status()
                with self._lock:
                    self.busy = None
                    self._progress(None, "")
                if on_done:
                    try:
                        on_done()
                    except Exception:
                        log.exception("on_done failed")

        threading.Thread(target=runner, name=f"pvr-{name}", daemon=True).start()
        return True

    def _require_game(self, game: Optional[Game] = None) -> Installer:
        inst = self.installer(game)
        if inst is None:
            raise InstallError(f"Set your {(game or self.game).name} folder first.")
        return inst

    def _refuse_if_game_running(self, game: Optional[Game] = None) -> None:
        game = game or self.game
        if self.refresh_procs().get(game.key):
            raise InstallError(f"{game.name} is running - close it first, then try again.")

    # -- install / uninstall ------------------------------------------------
    def install_now(self, game: Optional[Game] = None) -> None:
        game = game or self.game
        inst = self._require_game(game)
        self._refuse_if_game_running(game)
        was_off = inst.switched_off()
        self.log(f"Installing Portal VR Complete mod into {game.name}...")
        notes = inst.install(self._progress)
        for n in notes:
            self.log(n)
        if was_off:                       # updating must not quietly turn VR back on for someone playing normally
            inst.set_enabled(False)
        self.invalidate_status()
        self.log(f"Mod {read_mod_version(self.source_dir(game))} installed.".replace("  ", " "), "ok")

    def switch_now(self, enabled: bool) -> None:
        """VR mod on (the game starts in VR) or off (it starts like the untouched game)."""
        inst = self._require_game()
        self._refuse_if_game_running()
        moved = inst.set_enabled(enabled, self._progress)
        self.invalidate_status()
        if moved:
            self.log("VR mod switched on." if enabled else f"VR mod switched off - {self.game.name} will start normally.", "ok")

    def switch(self, enabled: bool, on_done=None) -> bool:
        return self.start_task("Switching", lambda: self.switch_now(enabled), on_done)

    def uninstall_now(self, keep_settings: bool = True) -> None:
        inst = self._require_game()
        self._refuse_if_game_running()
        self.log("Uninstalling Portal VR Complete mod...")
        for n in inst.uninstall(keep_settings, self._progress):
            self.log(n)
        self.invalidate_status()
        self.log("Mod uninstalled.", "ok")

    def install(self, on_done=None) -> bool:
        return self.start_task("Installing", self.install_now, on_done)

    def uninstall(self, keep_settings: bool = True, on_done=None) -> bool:
        return self.start_task("Uninstalling", lambda: self.uninstall_now(keep_settings), on_done)

    # -- updates --------------------------------------------------------------
    def unrecognised(self, game: Optional[Game] = None) -> bool:
        """Mod files with neither info.json nor checksums.json: playable, but updates leave them alone."""
        return checksums.own_mod(self.source_dir(game))

    def _warn_unrecognised(self) -> None:
        for g in GAMES:
            if self.unrecognised(g):
                self.log(f"Found unknown {g.name} mod files - updates won't touch them. "
                         "Press Download & repair to replace them.", "warn")

    def check_update_now(self) -> Optional[ReleaseInfo]:
        self.update_error = None
        try:
            self.latest_release, self.latest_launcher = fetch_bundle(include_prereleases=False)
        except UpdateError as exc:
            self.update_error = str(exc)
            self.latest_launcher = None
            self.log(f"Update check failed: {exc}", "warn")
            self._warn_unrecognised()
            return None
        self._remember_version()
        if self.update_available():
            self.log(f"Mod update available in release {self.latest_release.tag.lstrip('vV')} "
                     f"(your mods: {', '.join(f'{g.name} {read_mod_version(self.source_dir(g)) or chr(63)}' for g in GAMES)}).", "ok")
        if self.launcher_update_available():
            self.log(f"Launcher update available: {self.latest_launcher.tag} (you have {__version__}).", "ok")
        if paths.damaged_mod_folders():           # also beside an update: it explains the repair button
            self.log("Mod files are damaged or incomplete: press Download & repair.", "warn")
        elif not (self.update_available() or self.launcher_update_available()):
            if paths.missing_mod_folders():
                self.log("Mod files are missing: press Download mod files.", "warn")
            elif not any(self.unrecognised(g) for g in GAMES):
                self.log("Launcher and mod files are up to date.")
        self._warn_unrecognised()
        return self.latest_release

    def check_update(self, on_done=None) -> bool:
        """Look for updates in the background. Not a task: on a slow connection you can still install and play."""
        with self._lock:
            if self.checking:
                return False
            self.checking = True

        def runner() -> None:
            try:
                self.check_update_now()
            except Exception as exc:
                log.exception("Update check failed")
                self.log(f"Update check failed: {exc}", "warn")
            finally:
                with self._lock:
                    self.checking = False
                if on_done:
                    try:
                        on_done()
                    except Exception:
                        log.exception("on_done failed")

        threading.Thread(target=runner, name="pvr-update-check", daemon=True).start()
        return True

    def update_mod_now(self, replace_game: Optional[Game] = None) -> None:
        """Download the newest release and apply only what is newer: mod files, launcher, or both.

        `replace_game` also replaces that game's unrecognised files, keeping a backup."""
        self.status(force=True)
        if not self.latest_release:
            self.latest_release, self.latest_launcher = fetch_bundle(include_prereleases=False)
        rel, newest_launcher = self.latest_release, self.latest_launcher   # a check may replace these meanwhile
        mod = self.update_available() or bool(paths.missing_mod_folders()) or replace_game is not None
        launcher = self.launcher_update_available()
        if not rel.url and (mod or launcher):   # newest release, but without the zip
            self.manual_update_page = rel.page
            self.log("This release can't be installed from here: download it from the release page.", "warn")
            return
        replace = launcher and selfupdate.supported()
        if launcher and not replace:
            self.manual_update_page = newest_launcher.page
            self.log("This launcher can't replace itself here: download the new one from the release page.", "warn")
        if not (mod or replace):
            return
        # every game the mod is in gets the new files, not only the one on screen
        installed = [g for g in GAMES if self.mod_in_game(g)] if mod else []
        stale = [g for g in installed if self.installer(g).status().state == ModState.NEEDS_UPDATE]
        reinstall = []
        in_zip = set()

        # already known to need reinstalling: say "close the game" now, not after the download
        for g in installed:
            source = self.source_dir(g)
            number = rel.line.get(g.key)
            if g == replace_game or g in stale or checksums.damaged(source) or (number and number != read_mod_version(source)):
                self._refuse_if_game_running(g)

        def before_swap(changed: dict) -> None:
            in_zip.update(changed)
            if mod and not changed:
                self.log("This release has no mod files; kept the ones you have.", "warn")
            else:
                for g in GAMES if mod else ():
                    if g.mod_folder not in changed:
                        kept = "" if g.mod_folder in paths.missing_mod_folders() else "; kept the ones you have"
                        self.log(f"This release has no files for {g.name}{kept}.", "warn")
            # only games whose files are new, or whose installed copy was already behind
            reinstall.extend(g for g in installed if g.mod_folder in changed and (changed[g.mod_folder] or g in stale))
            for g in reinstall:
                self._refuse_if_game_running(g)

        current = {g.mod_folder: self.source_dir(g) for g in GAMES}
        replaced = (replace_game.mod_folder,) if replace_game else ()
        new_dir = paths.data_dir() / "_launcher_new" if replace else None
        self.log("Downloading update...")
        try:
            download_and_stage(rel, paths.data_dir(), self._progress, self.cancel_event, mod=mod, launcher_to=new_dir,
                               current=current, before_swap=before_swap,
                               keep=tuple(n for n, d in current.items() if checksums.own_mod(d) and n not in replaced),
                               backup=replaced)
        except UnexpectedLayout:
            self.manual_update_page = rel.page            # a newer layout: the user takes it from there
            self.log("This release can't be installed from here: download it from the release page.", "warn")
            raise
        if mod:
            for g in GAMES:
                source = self.source_dir(g)
                if g.mod_folder not in in_zip and checksums.has_mod(source) and not checksums.own_mod(source):
                    mark_checked(self.source_dir(g), rel.tag)
        self.invalidate_status()
        if mod and in_zip:
            self.log(f"Mod files from release {rel.tag.lstrip('vV')} downloaded.", "ok")
        for game in reinstall:
            self.install_now(game)
        if in_zip & set(replaced):
            self.log(f"Your previous {replace_game.name} mod files were kept in a .backup folder in data.", "ok")
        if replace:
            selfupdate.start(new_dir)
            self.restart_requested = True

    def update_mod(self, on_done=None, replace_game: Optional[Game] = None) -> bool:
        return self.start_task("Updating mod", lambda: self.update_mod_now(replace_game), on_done)

    # ------------------------------------------------------------------ what the window shows
    def install_action(self) -> Optional[Tuple[str, str]]:
        """(id, label) of the install / repair button, None when not needed. Missing files: see update_action."""
        if self.busy or not self.game_dir:
            return None
        st = self.status()
        if st.state == ModState.NOT_INSTALLED:
            return ("install", "Install VR mod")
        if st.state == ModState.NEEDS_UPDATE and st.missing:
            return ("repair", "Repair VR mod")
        return None

    def update_action(self) -> Optional[Tuple[str, str]]:
        """(id, label) of the one update button, for the mod, the launcher or both."""
        if self.busy:
            return None
        if self.game.mod_folder in paths.missing_mod_folders():       # also when there is a newer release
            if self.game.mod_folder in paths.damaged_mod_folders():
                return ("repair_files", "Download & repair")
            return ("get_files", "Download mod files")
        if self.update_available() or self.launcher_update_available():
            return ("update_files", "Update")
        return None

    def replace_action(self) -> Optional[Tuple[str, str]]:
        """(id, label) of the extra button for unrecognised mod files. Beside Update, which leaves them alone."""
        if self.busy or not self.unrecognised():
            return None
        return ("replace_files", "Download & repair")

    def perform(self, action_id: str) -> bool:
        if action_id == "detect":
            return self.detect_game()
        if action_id in ("install", "repair"):
            return self.install()
        if action_id in ("update_files", "get_files", "repair_files"):
            return self.update_mod()
        if action_id == "replace_files":
            return self.update_mod(replace_game=self.game)
        return False

    # ------------------------------------------------------------------ launching
    def play(self, on_done=None) -> bool:
        """Start the chosen game in VR (switching the mod on first when it was switched off).

        Playing without VR is deliberately not done here: switch the mod off and start the game from Steam as usual.
        """
        if not self.game_dir:
            self.log(f"Set your {self.game.name} folder first.", "error")
            return False
        st = self.status(force=True)
        if not st.can_switch_on:
            if st.state == ModState.NEEDS_UPDATE:
                self.log("The VR mod needs repairing first (some of its files are missing).", "error")
            else:
                self.log("The VR mod isn't installed yet - install it first.", "error")
            return False
        if self.refresh_procs().get(self.game.key):
            self.log(f"{self.game.name} is already running.", "warn")
            return False

        def job() -> None:
            if st.state == ModState.DISABLED:
                self.switch_now(True)
            self._start_game()

        return self.start_task(f"Starting {self.game.name} VR", job, on_done)

    def launch_options(self, game: Optional[Game] = None) -> str:
        return getattr(self.settings, self.launch_options_key(game))

    def launch_options_key(self, game: Optional[Game] = None) -> str:
        return "launch_options" if (game or self.game) == PORTAL2 else f"launch_options_{(game or self.game).key}"

    def launch_mode_key(self, game: Optional[Game] = None) -> str:
        return "launch_mode" if (game or self.game) == PORTAL2 else f"launch_mode_{(game or self.game).key}"

    def _start_game(self) -> None:
        game = self.game
        procs_now = self.refresh_procs()
        if self.status().state == ModState.NEEDS_UPDATE:
            self.log("Note: the installed mod files are older than the ones in the launcher.", "warn")
        if not procs_now["steam"]:
            self.log(f"Steam doesn't seem to be running - {game.name} may start it for you.", "warn")
        if not procs_now["steamvr"]:
            self.log("SteamVR isn't running yet - the mod will try to start it.", "warn")
        options = " ".join(self.launch_options().split())
        if "-insecure" not in options.split():
            self.log("Launch options have no -insecure flag; the VR mod needs it and will close the game without it.", "warn")
        try:
            if getattr(self.settings, self.launch_mode_key(game)) == "steam":
                url = f"steam://run/{game.appid}//{urllib.parse.quote(options)}/"
                if not procs.open_url(url):
                    raise OSError("could not hand the launch to Steam")
            else:
                exe = self.game_dir / game.exe
                options = f"{game.exe_args} {options}".strip()
                if not exe.is_file():
                    raise FileNotFoundError(f"{exe} not found")
                if os.name == "nt":
                    cmd = f'"{exe}" {options}'.strip()
                else:
                    cmd = [str(exe)] + (shlex.split(options) if options else [])
                procs.start_detached(cmd, cwd=str(self.game_dir))
        except Exception as exc:
            raise InstallError(f"Could not launch {game.name}: {exc}") from exc
        self.log(f"Launching {game.name} in VR...", "ok")

    # ------------------------------------------------------------------ misc
    def update_setting(self, key: str, value) -> None:
        """Change a launcher setting and save it."""
        setattr(self.settings, key, value)
        self.settings.save()

    def shutdown(self) -> None:
        self.cancel_event.set()
        self.stop_monitor()
