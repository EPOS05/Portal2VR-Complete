# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
import hashlib
import io
import json
import threading
import zipfile
from http.server import BaseHTTPRequestHandler, HTTPServer

import pytest

from conftest import add_lists
from pvr import checksums
from pvr.updater import ReleaseInfo, UnexpectedLayout, UpdateError, download_and_stage, fetch_bundle, read_version


def build_zip(wrapper="", extra=None, with_marker=True):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        if with_marker:
            z.writestr(f"{wrapper}portal_vr_complete.exe", b"exe")
            z.writestr(f"{wrapper}data/modfiles/bin/d3d9.dll", b"new-dll")
        z.writestr(f"{wrapper}data/modfiles/VR/config.txt", "TurnSpeed=0.15\n")
        if with_marker:
            z.writestr(f"{wrapper}data/modfiles_portal1/bin/d3d9.dll", b"portal-dll")
        for name, data in (extra or {}).items():
            z.writestr(name, data)
    if with_marker:
        add_lists(buf, f"{wrapper}data/modfiles/", f"{wrapper}data/modfiles_portal1/")
    return buf.getvalue()


class Server:
    def __init__(self, routes):
        outer = self

        class H(BaseHTTPRequestHandler):
            def do_GET(self):
                status, body, headers = outer.routes.get(self.path, (404, b"", {}))
                self.send_response(status)
                for k, v in headers.items():
                    self.send_header(k, v)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *a):
                pass

        self.routes = routes
        self.httpd = HTTPServer(("127.0.0.1", 0), H)
        self.url = f"http://127.0.0.1:{self.httpd.server_port}"
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def close(self):
        self.httpd.shutdown()


@pytest.fixture
def server():
    s = Server({})
    yield s
    s.close()


def release(server, zip_bytes, digest=True):
    """A release whose zip is served at /mod.zip."""
    server.routes["/mod.zip"] = (200, zip_bytes, {})
    return ReleaseInfo("v0.3.0", "v0.3.0", False, "2026-01-02", "mod.zip", server.url + "/mod.zip", len(zip_bytes),
                       hashlib.sha256(zip_bytes).hexdigest() if digest else None, "https://example/r")


def test_rate_limit_message(server):
    server.routes["/api"] = (403, b"{}", {"X-RateLimit-Reset": "9999999999"})
    with pytest.raises(UpdateError, match="rate-limiting"):
        fetch_bundle(api_url=server.url + "/api")


def test_unreachable_server_message():
    with pytest.raises(UpdateError, match="Could not reach GitHub"):
        fetch_bundle(api_url="http://127.0.0.1:9/x", timeout=2)


@pytest.mark.parametrize("wrapper", ["", "portal2vr-v0.3.0/"])
def test_download_stage_and_swap(server, tmp_path, wrapper):
    z = build_zip(wrapper)
    rel = release(server, z)
    dest = tmp_path / "dest"
    (dest / "modfiles").mkdir(parents=True)
    (dest / "modfiles" / "old.txt").write_text("old")
    seen = []
    out = download_and_stage(rel, dest, lambda f, t: seen.append(f))
    assert out == dest / "modfiles"
    assert (out / "bin" / "d3d9.dll").read_bytes() == b"new-dll"
    assert not (out / "old.txt").exists()
    assert read_version(out) == "v0.3.0"
    assert seen[-1] == 1.0 and seen == sorted(seen)
    assert not (dest / "_download").exists() and not (dest / "modfiles.old").exists()


def test_bad_digest_keeps_existing_files(server, tmp_path):
    z = build_zip()
    rel = release(server, z)
    server.routes["/mod.zip"] = (200, z + b"tampered", {})
    dest = tmp_path / "dest"
    (dest / "modfiles").mkdir(parents=True)
    (dest / "modfiles" / "keep.txt").write_text("keep")
    with pytest.raises(UpdateError, match="integrity"):
        download_and_stage(rel, dest)
    assert (dest / "modfiles" / "keep.txt").read_text() == "keep"


def test_zip_slip_is_blocked(server, tmp_path):
    z = build_zip(extra={"../../evil.txt": "pwned"})
    rel = release(server, z, digest=False)
    dest = tmp_path / "dest"
    with pytest.raises(UpdateError, match="Unsafe path"):
        download_and_stage(rel, dest)
    assert not (tmp_path / "evil.txt").exists() and not (dest.parent / "evil.txt").exists()


def test_archive_without_mod_is_rejected_and_old_files_survive(server, tmp_path):
    z = build_zip(with_marker=False, extra={})     # no launcher either, so not a release of ours
    rel = release(server, z, digest=False)
    dest = tmp_path / "dest"
    (dest / "modfiles").mkdir(parents=True)
    (dest / "modfiles" / "keep.txt").write_text("keep")
    with pytest.raises(UpdateError, match="does not look like"):
        download_and_stage(rel, dest)
    assert (dest / "modfiles" / "keep.txt").exists()


def test_a_plain_mod_zip_is_not_accepted(server, tmp_path):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("bin/d3d9.dll", b"new-dll")
    add_lists(buf, "")
    with pytest.raises(UnexpectedLayout):
        download_and_stage(release(server, buf.getvalue()), tmp_path / "dest")
    assert not (tmp_path / "dest" / "modfiles").exists()


def listing(server, *tags):
    """An API answer holding one release per tag, in the order given."""
    asset = {"name": "PortalVRComplete.zip", "browser_download_url": "https://example/z", "size": 1}
    server.routes["/api"] = (200, json.dumps([{"tag_name": t, "assets": [asset]} for t in tags]).encode(), {})
    return fetch_bundle(api_url=server.url + "/api")


@pytest.mark.parametrize("tag, mod, launcher", [
    ("launcher-v5.5.0-mod-v5.5.0", "v5.5.0", "launcher-v5.5.0"),
    ("v9.0.0", "v9.0.0", "launcher-v9.0.0"),
    ("9.0.1", "v9.0.1", "launcher-v9.0.1"),
])
def test_both_tag_formats(server, tag, mod, launcher):
    got_mod, got_launcher = listing(server, tag)
    assert (got_mod.tag, got_launcher.tag) == (mod, launcher)


def test_highest_version_wins_over_list_order(server):
    mod, _ = listing(server, "launcher-v5.9.0-mod-v5.9.0", "v9.0.10", "v9.0.2")
    assert mod.tag == "v9.0.10"


def test_other_tags_are_ignored(server):
    with pytest.raises(UpdateError, match="No downloadable release"):
        listing(server, "nightly", "v9", "v9.0.0-test")


@pytest.mark.parametrize("assets", [[], [{"name": "renamed.zip"}]])
@pytest.mark.parametrize("older", [True, False])
def test_newest_release_without_the_zip_points_to_its_page(server, assets, older):
    zipped = {"name": "PortalVRComplete.zip", "browser_download_url": "https://example/z", "size": 1}
    releases = [{"tag_name": "v9.1.0", "assets": assets, "html_url": "https://example/page"}]
    if older:
        releases.append({"tag_name": "v9.0.0", "assets": [zipped]})
    server.routes["/api"] = (200, json.dumps(releases).encode(), {})
    mod, launcher = fetch_bundle(api_url=server.url + "/api")
    assert (mod.tag, mod.url, mod.page) == ("v9.1.0", "", "https://example/page")
    assert (launcher.tag, launcher.url) == ("launcher-v9.1.0", "")


def mod_zip(folders):
    """folders: {name: (mod number, dll bytes)}, laid out as in a release."""
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("portal_vr_complete.exe", b"exe")
        for name, (number, dll) in folders.items():
            z.writestr(f"data/{name}/bin/d3d9.dll", dll)
            z.writestr(f"data/{name}/info.json", json.dumps({"tag": "x", "version": number}))
    add_lists(buf, *(f"data/{name}/" for name in folders))
    return buf.getvalue()


def have(dest, name, number, dll=b"old"):
    (dest / name / "bin").mkdir(parents=True)
    (dest / name / "bin" / "d3d9.dll").write_bytes(dll)
    (dest / name / "info.json").write_text(json.dumps({"tag": "v0.1.0", "version": number}))
    checksums.write(dest / name)                    # a released copy has its list


@pytest.mark.parametrize("number, dll", [("1.0.0", b"old"), ("1.0.1", b"new")])
def test_files_are_only_replaced_when_the_mod_number_changes(server, tmp_path, number, dll):
    have(tmp_path, "modfiles", "1.0.0")
    seen = []
    out = download_and_stage(release(server, mod_zip({"modfiles": (number, b"new")})), tmp_path,
                             before_swap=seen.append)
    assert (out / "bin" / "d3d9.dll").read_bytes() == dll
    assert read_version(out) == "v0.3.0"
    assert seen == [{"modfiles": number != "1.0.0"}]


@pytest.mark.parametrize("present, missing", [("modfiles", "modfiles_portal1"), ("modfiles_portal1", "modfiles")])
def test_a_missing_game_keeps_its_files(server, tmp_path, present, missing):
    have(tmp_path, "modfiles", "1.0.0")
    have(tmp_path, "modfiles_portal1", "1.0.0")
    download_and_stage(release(server, mod_zip({present: ("2.0.0", b"new")})), tmp_path)
    assert (tmp_path / present / "bin" / "d3d9.dll").read_bytes() == b"new"
    assert (tmp_path / missing / "bin" / "d3d9.dll").read_bytes() == b"old"
    assert read_version(tmp_path / missing) == "v0.1.0"


def test_no_mod_files_still_updates_the_launcher(server, tmp_path):
    have(tmp_path, "modfiles", "1.0.0")
    download_and_stage(release(server, mod_zip({})), tmp_path, launcher_to=tmp_path / "app")
    assert (tmp_path / "app" / "portal_vr_complete.exe").is_file()
    assert (tmp_path / "modfiles" / "bin" / "d3d9.dll").read_bytes() == b"old"


@pytest.mark.parametrize("listed", [True, False])
def test_the_list_alone_makes_a_downloaded_folder_a_mod(server, tmp_path, listed):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("portal_vr_complete.exe", b"exe")
        z.writestr("data/modfiles/bin/other.dll" if listed else "data/modfiles/bin/d3d9.dll", b"new")
    if listed:
        add_lists(buf, "data/modfiles/")
    have(tmp_path, "modfiles", "1.0.0")
    out = download_and_stage(release(server, buf.getvalue()), tmp_path)
    assert (out / "bin" / "other.dll").is_file() == listed
    assert (out / "bin" / "d3d9.dll").is_file() != listed       # without a list the old copy stays
