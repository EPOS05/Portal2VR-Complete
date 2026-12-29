# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Process helpers: who is running, start things detached, open steam:// URLs."""
from __future__ import annotations

import ctypes
import logging
import os
import subprocess
import sys
from pathlib import Path
from typing import Dict, Optional, Sequence, Union

log = logging.getLogger("pvr.procs")

_CREATE_NO_WINDOW = 0x08000000
_DETACHED_PROCESS = 0x00000008
_CREATE_NEW_PROCESS_GROUP = 0x00000200


def running_process_names() -> set:
    """Lower-case names of all running processes (best effort; empty set on failure)."""
    try:
        if os.name == "nt":
            out = subprocess.run(
                ["tasklist", "/FO", "CSV", "/NH"], capture_output=True, text=True, timeout=8,
                creationflags=_CREATE_NO_WINDOW,
            ).stdout
            names = set()
            for line in out.splitlines():
                line = line.strip()
                if line.startswith('"'):
                    names.add(line.split('","')[0].strip('"').lower())
            return names
        out = subprocess.run(["ps", "-A", "-o", "comm="], capture_output=True, text=True, timeout=8).stdout
        return {ln.strip().lower() for ln in out.splitlines() if ln.strip()}
    except Exception as exc:
        log.debug("process listing failed: %s", exc)
        return set()


def running_paths(name: str) -> list:
    """Full paths of the running programs called `name`; None stands for one whose path can't be read."""
    name = name.lower()
    try:
        if os.name == "nt":
            out = subprocess.run(["tasklist", "/FO", "CSV", "/NH", "/FI", f"IMAGENAME eq {name}"],
                                 capture_output=True, text=True, timeout=8, creationflags=_CREATE_NO_WINDOW).stdout
            rows = [line.strip().split('","') for line in out.splitlines() if line.strip().startswith('"')]
            return [_windows_path(int(r[1])) for r in rows if r[0].strip('"').lower() == name]
        found = []
        for proc in Path("/proc").glob("[0-9]*"):
            try:
                if (proc / "comm").read_text().strip().lower() == name:
                    found.append(os.readlink(proc / "exe"))
            except PermissionError:
                found.append(None)
            except OSError:
                continue                                    # it has just closed
        return found
    except Exception as exc:
        log.debug("could not find where %s runs from: %s", name, exc)
        return [None]


def _windows_path(pid: int) -> Optional[str]:
    """None when Windows won't say, for instance for a program run as administrator."""
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.restype = ctypes.c_void_p
    handle = kernel32.OpenProcess(0x1000, False, pid)        # PROCESS_QUERY_LIMITED_INFORMATION
    if not handle:
        return None
    try:
        buffer = ctypes.create_unicode_buffer(32768)
        size = ctypes.c_uint32(len(buffer))
        if kernel32.QueryFullProcessImageNameW(ctypes.c_void_p(handle), 0, buffer, ctypes.byref(size)):
            return buffer.value
        return None
    finally:
        kernel32.CloseHandle(ctypes.c_void_p(handle))


def _inside(path: str, folder: str) -> bool:
    def clean(p: str) -> str:
        return os.path.normcase(os.path.realpath(p))
    return clean(path).startswith(clean(folder).rstrip(os.sep) + os.sep)


def _portal_running(names: set, portal1_dir: str) -> bool:
    """Portal runs on hl2.exe, as Half-Life 2 and others do, so only one from Portal's folder counts.
    Without a known folder, or a readable path, it counts: better to ask to close a game than to change its files."""
    for exe in ("hl2.exe", "hl2_linux"):
        if exe in names:
            if not portal1_dir:
                return True
            if any(p is None or _inside(p, portal1_dir) for p in running_paths(exe)):
                return True
    return False


def snapshot(portal1_dir: str = "") -> Dict[str, bool]:
    names = running_process_names()
    return {
        "steam": "steam.exe" in names or "steam" in names,
        "steamvr": bool(names & {"vrserver.exe", "vrmonitor.exe", "vrserver", "vrmonitor"}),
        "portal2": "portal2.exe" in names or "portal2_linux" in names,
        "portal1": _portal_running(names, portal1_dir),
    }


def start_detached(command: Union[str, Sequence[str]], cwd: Optional[str] = None) -> subprocess.Popen:
    """Start a process that survives the launcher closing and has no console window."""
    kwargs: dict = {"cwd": cwd, "close_fds": True}
    if os.name == "nt":
        kwargs["creationflags"] = _DETACHED_PROCESS | _CREATE_NEW_PROCESS_GROUP | _CREATE_NO_WINDOW
    else:
        kwargs["start_new_session"] = True
    return subprocess.Popen(command, **kwargs)


def open_url(url: str) -> bool:
    """Open a URL or steam:// link with the OS handler."""
    try:
        if os.name == "nt":
            os.startfile(url)  # type: ignore[attr-defined]
        elif sys.platform == "darwin":
            subprocess.Popen(["open", url])
        else:
            subprocess.Popen(["xdg-open", url])
        return True
    except Exception as exc:
        log.warning("Could not open %s: %s", url, exc)
        return False


def open_folder(path: str) -> None:
    open_url(path)
