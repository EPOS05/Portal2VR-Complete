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
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Optional

from . import GITHUB_RELEASES_API, __version__
from .fsutil import safe_join

log = logging.getLogger("pvr.updater")

API_URL = GITHUB_RELEASES_API
LAUNCHER_TAG_PREFIX = "launcher-"   # launcher releases are tagged launcher-v4.0.0, mod releases v0.3.0
MARKER_FILE = "bin/d3d9.dll"          # a valid mod archive must contain this
VERSION_FILE = "version.json"
BUNDLE_NAME = "PortalVRComplete.zip"
# a release tag carries both versions, e.g. launcher-v4.3.0-mod-v0.5.0
BUNDLE_TAG = re.compile(r"launcher-v(\d+(?:\.\d+)*)-mod-(v\d+(?:\.\d+)*(?:-[\w.]+)?)", re.IGNORECASE)
# the short form, e.g. v9.0.0: one number for the whole project
PLAIN_TAG = re.compile(r"v?(\d+\.\d+\.\d+)", re.IGNORECASE)
EXE_NAME = "portal_vr_complete.exe"

ProgressCb = Callable[[float, str], None]


class UpdateError(Exception):
    """Raised with a message that is safe to show to the user."""


class Cancelled(UpdateError):
    pass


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
    """Highest-versioned release holding the bundle zip. Returns (mod, launcher): both point at the same zip, and each
    carries its own version, so the two are compared separately."""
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
        if zipped and versions:
            found.append((versions, rel, zipped))
    if found:
        # not simply the first one: an old release published again is listed as the newest
        (launcher, mod), rel, zipped = max(found, key=lambda f: (version_key(f[0][0]), version_key(f[0][1])))
        digest = str(zipped.get("digest") or "")

        def part(tag: str) -> ReleaseInfo:
            return ReleaseInfo(tag, str(rel.get("name") or tag), bool(rel.get("prerelease")),
                               str(rel.get("published_at") or ""), BUNDLE_NAME, str(zipped["browser_download_url"]),
                               int(zipped.get("size") or 0),
                               digest.split(":", 1)[1] if digest.startswith("sha256:") else None,
                               str(rel.get("html_url") or ""))
        return part(mod), part(LAUNCHER_TAG_PREFIX + "v" + launcher)
    raise UpdateError("No downloadable release found on GitHub.")


def read_version(mod_dir: Path) -> Optional[str]:
    try:
        return json.loads((Path(mod_dir) / VERSION_FILE).read_text(encoding="utf-8")).get("tag")
    except Exception:
        return None


def _find_mod_root(staging: Path) -> Optional[Path]:
    """The archive may have the files at top level or wrapped in one folder."""
    for depth_dir in [staging, *[p for p in staging.iterdir() if p.is_dir()]]:
        for root in (depth_dir, depth_dir / "data" / "modfiles"):   # plain mod zip, or the bundle
            if (root / MARKER_FILE).is_file():
                return root
    return None


def _swap_in(new: Path, final: Path, tag: str) -> None:
    """Replace the folder `final` with `new`, keeping the old one until the move succeeded."""
    (new / VERSION_FILE).write_text(json.dumps({"tag": tag}), encoding="utf-8")
    old = final.with_name(final.name + ".old")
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
    shutil.rmtree(old, ignore_errors=True)


def download_and_stage(release: ReleaseInfo, dest_root: Path, progress: Optional[ProgressCb] = None,
                       cancel: Optional[threading.Event] = None, timeout: float = 30,
                       opener=urllib.request.urlopen, mod: bool = True, launcher_to: Optional[Path] = None) -> Path:
    """With `launcher_to`, the launcher folder of a bundle is also unpacked there (without its data folder).
    With mod=False the mod files are left alone.

    Download `release` and install it as <dest_root>/modfiles. Returns that folder."""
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

        if launcher_to is not None:
            app = next((d for d in [staging, *staging.iterdir()] if (d / EXE_NAME).is_file()), None)
            if app is None:
                raise UpdateError(f"The archive has no launcher ({EXE_NAME} missing).")
            shutil.rmtree(launcher_to, ignore_errors=True)
            shutil.copytree(app, launcher_to, ignore=lambda d, names: ["data"] if Path(d) == app else [])
        root = _find_mod_root(staging) if mod else None
        if mod and root is None:
            raise UpdateError(f"The archive does not look like the Portal VR Complete mod ({MARKER_FILE} missing).")

        # other games' folders (data/modfiles_<game>) come along every time: the launcher update leaves data alone
        for base in [staging, *[p for p in staging.iterdir() if p.is_dir()]]:
            for folder in sorted((base / "data").glob("modfiles_*")):
                if folder.is_dir():
                    _swap_in(folder, dest_root / folder.name, release.tag)

        if not mod:
            return dest_root / "modfiles"
        final = dest_root / "modfiles"
        _swap_in(root, final, release.tag)
        report(1.0, "Mod files ready")
        return final
    finally:
        shutil.rmtree(work, ignore_errors=True)
