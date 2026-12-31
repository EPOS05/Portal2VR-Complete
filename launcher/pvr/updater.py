# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Fetch the latest Portal VR Complete mod release from GitHub and stage it safely.

What it takes care of:
* uses only the standard library (no `requests`),
* understands rate limits / HTTP errors and gives human-readable messages,
* can skip or include pre-releases,
* verifies GitHub's sha256 digest when the API provides one,
* extracts into a staging folder with a zip-slip guard and swaps it in atomically,
  so a failed download can never destroy the mod files you already have.
"""
from __future__ import annotations

import hashlib
import json
import logging
import os
import re
import shutil
import threading
import time
import urllib.error
import urllib.request
import zipfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Optional

from . import GITHUB_RELEASES_API, GITHUB_URL, __version__, checksums
from .fsutil import safe_join

log = logging.getLogger("pvr.updater")

API_URL = GITHUB_RELEASES_API
LAUNCHER_TAG_PREFIX = "launcher-"   # launcher releases are tagged launcher-v4.0.0, mod releases v0.3.0
BUNDLE_NAME = "PortalVRComplete.zip"
# a release tag carries both versions, e.g. launcher-v4.3.0-mod-v0.5.0
BUNDLE_TAG = re.compile(r"launcher-v(\d+(?:\.\d+)*)-mod-(v\d+(?:\.\d+)*(?:-[\w.]+)?)", re.IGNORECASE)
# the short form, e.g. v9.0.0: one number for the whole project
PLAIN_TAG = re.compile(r"v?(\d+\.\d+\.\d+)", re.IGNORECASE)
EXE_NAME = "portal_vr_complete.exe"
# hidden in a release's description: <!-- pvr launcher=7f3a9c21 portal2=0.8.2 portal1=0.1.0 -->
HIDDEN_LINE = re.compile(r"<!--\s*pvr\s+(.*?)-->", re.IGNORECASE)

ProgressCb = Callable[[float, str], None]


class UpdateError(Exception):
    """Raised with a message that is safe to show to the user."""


class Cancelled(UpdateError):
    pass


class UnexpectedLayout(UpdateError):
    """The zip downloaded fine but isn't laid out as this launcher expects; the release page has to explain."""


@dataclass
class ReleaseInfo:
    tag: str
    name: str
    prerelease: bool
    published_at: str
    asset_name: str
    url: str
    size: int
    sha256: Optional[str]
    page: str
    line: dict = field(default_factory=dict)    # the hidden line's values, {} without one


def read_line(body: str) -> dict:
    found = HIDDEN_LINE.search(body)
    return dict(re.findall(r"(\w+)=([\w.\-]+)", found.group(1))) if found else {}


def _headers() -> dict:
    return {
        "User-Agent": f"PortalVRComplete/{__version__}",
        "Accept": "application/vnd.github+json",
        "X-GitHub-Api-Version": "2022-11-28",
    }


def _open(url: str, timeout: float, opener=urllib.request.urlopen):
    req = urllib.request.Request(url, headers=_headers())
    try:
        return opener(req, timeout=timeout)
    except urllib.error.HTTPError as exc:
        if exc.code in (403, 429):
            reset = exc.headers.get("X-RateLimit-Reset") if exc.headers else None
            when = ""
            if reset and reset.isdigit():
                mins = max(1, int((int(reset) - time.time()) / 60))
                when = f" Try again in about {mins} min."
            raise UpdateError("GitHub is rate-limiting requests from this connection." + when) from exc
        if exc.code == 404:
            raise UpdateError("Release not found on GitHub (HTTP 404).") from exc
        raise UpdateError(f"GitHub returned HTTP {exc.code}.") from exc
    except urllib.error.URLError as exc:
        raise UpdateError(f"Could not reach GitHub ({exc.reason}). Check your internet connection.") from exc
    except TimeoutError as exc:
        raise UpdateError("GitHub did not answer in time.") from exc


def version_key(tag: Optional[str]) -> tuple:
    """Loose ordering for tags like v0.2.0-preview.1 (a final release outranks its previews)."""
    if not tag:
        return ((), 0, ())
    base, _, pre = tag.lstrip("vV").partition("-")
    nums = tuple(int(n) for n in re.findall(r"\d+", base))
    pre_nums = tuple(int(n) for n in re.findall(r"\d+", pre))
    return (nums, 0 if pre else 1, pre_nums)


def _tag_versions(tag: str) -> Optional[tuple]:
    """(launcher, mod) from either tag format, None for any other tag."""
    old = BUNDLE_TAG.fullmatch(tag)
    if old:
        return old.group(1), old.group(2)
    plain = PLAIN_TAG.fullmatch(tag)
    return (plain.group(1), "v" + plain.group(1)) if plain else None


def fetch_bundle(include_prereleases: bool = True, timeout: float = 15, api_url: str = API_URL,
                 opener=urllib.request.urlopen):
    """Highest-versioned release with a recognised tag. Returns (mod, launcher): both point at the same zip, and each
    carries its own version, so the two are compared separately.

    When that release has no bundle zip (missing or renamed), both have an empty `url`: it can only be fetched by
    hand, from its `page`. Older releases are never used instead."""
    with _open(api_url, timeout, opener) as resp:
        try:
            releases = json.loads(resp.read().decode("utf-8"))
        except ValueError as exc:
            raise UpdateError("GitHub sent an unreadable answer.") from exc
    if not isinstance(releases, list):
        raise UpdateError("Unexpected answer from GitHub.")
    found = []
    for rel in releases:
        if rel.get("draft") or (rel.get("prerelease") and not include_prereleases):
            continue
        zipped = next((a for a in rel.get("assets", []) if a.get("name") == BUNDLE_NAME), None)
        versions = _tag_versions(str(rel.get("tag_name", "")).strip())
        if versions:
            found.append((versions, rel, zipped))
    if not found:
        raise UpdateError("No downloadable release found on GitHub.")
    # not simply the first one: an old release published again is listed as the newest
    (launcher, mod), rel, zipped = max(found, key=lambda f: (version_key(f[0][0]), version_key(f[0][1])))
    asset = zipped or {}
    digest = str(asset.get("digest") or "")

    def part(tag: str) -> ReleaseInfo:
        return ReleaseInfo(tag, str(rel.get("name") or tag), bool(rel.get("prerelease")),
                           str(rel.get("published_at") or ""), BUNDLE_NAME, str(asset.get("browser_download_url") or ""),
                           int(asset.get("size") or 0),
                           digest.split(":", 1)[1] if digest.startswith("sha256:") else None,
                           str(rel.get("html_url") or GITHUB_URL + "/releases"),
                           read_line(str(rel.get("body") or "")))
    return part(mod), part(LAUNCHER_TAG_PREFIX + "v" + launcher)


def read_version(mod_dir: Path) -> Optional[str]:
    return checksums.read_info(mod_dir).get("tag")


def read_checked(mod_dir: Path) -> Optional[str]:
    """The newest release that was tried and had nothing for this folder, or None."""
    return checksums.read_info(mod_dir).get("checked")


def mark_checked(mod_dir: Path, tag: str) -> None:
    """Note that release `tag` had nothing for these files. Their own tag stays: that is where they came from."""
    try:
        checksums.write_info(mod_dir, {**checksums.read_info(mod_dir), "checked": tag})
    except OSError as exc:                     # not worth failing an update: it is only offered again
        log.warning("could not write %s: %s", Path(mod_dir) / checksums.INFO, exc)


def _find_mod_root(staging: Path) -> Optional[Path]:
    """Portal 2's files in the bundle, which may be wrapped in one folder."""
    for depth_dir in [staging, *[p for p in staging.iterdir() if p.is_dir()]]:
        root = depth_dir / "data" / "modfiles"
        if checksums.released(root):
            return root
    return None


def _files(folder: Path) -> set:
    return {p.relative_to(folder).as_posix() for p in checksums.mod_files(folder)}


def _keep_if_same_number(new: Path, current: Path, kept: Path) -> Optional[Path]:
    """A copy of `current` to use instead of `new`, when both carry the same mod number: the mod did not change, so
    its files stay as they are and only the release tag moves on. None when the new files should be used."""
    from .components import read_mod_version         # components imports this module
    number = read_mod_version(new)
    if not number or number != read_mod_version(current) or not checksums.has_mod(current):
        return None
    if checksums.damaged(current):
        return None
    if (new / checksums.FILE).is_file() and not (current / checksums.FILE).is_file():
        return None
    if not _files(new) <= _files(current):           # something is missing from the old copy: take the new one
        return None
    shutil.copytree(current, kept)
    info = checksums.read_info(kept)
    info["version"] = number
    info.pop("checked", None)                        # this release does have the folder
    checksums.write_info(kept, info)
    return kept


def _free_backup(final: Path) -> Path:
    """<name>.backup, or .backup2 and so on: an earlier backup is never overwritten."""
    path, n = final.with_name(final.name + ".backup"), 1
    while path.exists():
        n += 1
        path = final.with_name(f"{final.name}.backup{n}")
    return path


def _swap_in(new: Path, final: Path, tag: str, backup: bool = False) -> None:
    """Replace the folder `final` with `new`, keeping the old one until the move succeeded, or for good with
    `backup`."""
    info = checksums.read_info(new)          # keep what else the release put in it (the mod's own number)
    info["tag"] = tag
    checksums.write_info(new, info)
    old = _free_backup(final) if backup else final.with_name(final.name + ".old")
    if old.exists():
        shutil.rmtree(old, ignore_errors=True)
    if final.exists():
        os.replace(final, old)
    try:
        shutil.move(str(new), str(final))
    except Exception:
        if old.exists() and not final.exists():
            os.replace(old, final)
        raise
    if not backup:
        shutil.rmtree(old, ignore_errors=True)
    elif old.exists():
        log.info("kept the previous files in %s", old)


def download_and_stage(release: ReleaseInfo, dest_root: Path, progress: Optional[ProgressCb] = None,
                       cancel: Optional[threading.Event] = None, timeout: float = 30,
                       opener=urllib.request.urlopen, mod: bool = True, launcher_to: Optional[Path] = None,
                       current: Optional[dict] = None, before_swap: Optional[Callable[[dict], None]] = None,
                       keep: tuple = (), backup: tuple = ()) -> Path:
    """With `launcher_to`, the launcher folder of a bundle is also unpacked there (without its data folder).
    With mod=False the mod files are left alone.

    Download `release` and install it as <dest_root>/modfiles. Returns that folder.

    A game whose folder is missing from the zip (or has no checksums.json) keeps the files it has.
    `current` maps a folder name to the files in use now; a game whose mod number is the same as there keeps them too.
    `before_swap` is called with {folder name: True if its files are new} before anything
    is replaced, and may raise to stop the update.
    Folders named in `keep` are never replaced. Those named in `backup` are saved as <name>.backup first."""
    dest_root = Path(dest_root)
    work = dest_root / "_download"
    if work.exists():
        shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    report = progress or (lambda f, t: None)
    try:
        archive = work / "mod.zip"
        report(0.0, f"Downloading {release.asset_name}")
        sha = hashlib.sha256()
        with _open(release.url, timeout, opener) as resp, open(archive, "wb") as out:
            total = int(resp.headers.get("Content-Length") or release.size or 0)
            done, last = 0, 0.0
            while True:
                if cancel is not None and cancel.is_set():
                    raise Cancelled("Download cancelled.")
                chunk = resp.read(1 << 16)
                if not chunk:
                    break
                out.write(chunk)
                sha.update(chunk)
                done += len(chunk)
                now = time.monotonic()
                if total and now - last > 0.1:       # throttle UI updates
                    report(0.8 * done / total, f"Downloading {release.asset_name}")
                    last = now
        if release.sha256 and sha.hexdigest().lower() != release.sha256.lower():
            raise UpdateError("Downloaded file failed its integrity check (sha256 mismatch). Try again.")

        report(0.82, "Extracting")
        staging = work / "staging"
        staging.mkdir()
        try:
            with zipfile.ZipFile(archive) as zf:
                members = [m for m in zf.infolist() if not m.is_dir()]
                for i, m in enumerate(members, 1):
                    target = safe_join(staging, m.filename)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with zf.open(m) as src, open(target, "wb") as dst:
                        shutil.copyfileobj(src, dst)
                    if i % 5 == 0:
                        report(0.82 + 0.15 * i / len(members), "Extracting")
        except zipfile.BadZipFile as exc:
            raise UpdateError("The downloaded file is not a valid zip archive.") from exc
        except ValueError as exc:
            raise UpdateError(str(exc)) from exc

        # everything is checked before anything is replaced
        app = None
        bundle = next((d for d in [staging, *staging.iterdir()] if (d / EXE_NAME).is_file()), None)
        if bundle is None:                           # not our bundle: the release page has to explain
            raise UnexpectedLayout(f"The archive does not look like Portal VR Complete ({EXE_NAME} missing).")
        if launcher_to is not None:
            app = bundle
        bases = [staging, *[p for p in staging.iterdir() if p.is_dir()]]
        found = {}                                   # folder name -> its files in the zip
        root = _find_mod_root(staging)
        if root is not None:
            found["modfiles"] = root
        for base in bases:
            for folder in sorted((base / "data").glob("modfiles_*")):
                if checksums.released(folder):
                    found[folder.name] = folder
        if not mod:
            found = {}
        found = {name: new for name, new in found.items() if name not in keep}

        for folder in found.values():
            # a download may come without info.json: it is written when the folder is swapped in
            if set(checksums.damaged(folder)) - {checksums.INFO}:
                raise UpdateError("The downloaded mod files are incomplete (antivirus may have removed one). "
                                  "Nothing was changed.")

        changed = {}
        for name in list(found):
            old = Path((current or {}).get(name) or dest_root / name)
            kept = _keep_if_same_number(found[name], old, work / "kept" / name)
            changed[name] = kept is None
            if kept is not None:
                found[name] = kept
        if before_swap is not None:
            before_swap(changed)

        if app is not None:
            shutil.rmtree(launcher_to, ignore_errors=True)
            shutil.copytree(app, launcher_to, ignore=lambda d, names: ["data"] if Path(d) == app else [])

        for name, folder in found.items():
            _swap_in(folder, dest_root / name, release.tag, name in backup)

        final = dest_root / "modfiles"
        if not mod:
            return final
        report(1.0, "Mod files ready")
        return final
    finally:
        shutil.rmtree(work, ignore_errors=True)
