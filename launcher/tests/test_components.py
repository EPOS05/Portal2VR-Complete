# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
import io
import json
import zipfile

from conftest import add_lists
from pvr import paths
from pvr.components import read_mod_version
from pvr.installer import Installer, list_mod_files
from pvr.updater import ReleaseInfo, download_and_stage, read_version


def test_number_comes_from_info_json(tmp_path):
    assert read_mod_version(tmp_path) == ""
    (tmp_path / "info.json").write_text(json.dumps({"version": "0.8.1"}))
    assert read_mod_version(tmp_path) == "0.8.1"


def test_number_is_recorded_but_not_installed(mod_source, game_dir, tmp_path):
    (mod_source / "info.json").write_text(json.dumps({"tag": "v6.1.0", "version": "0.8.1"}))
    inst = Installer(mod_source, game_dir, data_dir=tmp_path / "idata")
    inst.install()
    assert "info.json" not in list_mod_files(mod_source)
    assert not (game_dir / "info.json").exists()
    assert inst.status().mod_version == "0.8.1"
    (mod_source / "info.json").write_text(json.dumps({"tag": "v9.0.0", "version": "0.9.0"}))
    assert inst.status().mod_version == "0.8.1"     # still what is in the game


def test_update_keeps_other_games_and_notices_missing_ones(tmp_path, monkeypatch):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for name in ("portal_vr_complete.exe", "data/modfiles/bin/d3d9.dll", "data/modfiles_portal1/bin/d3d9.dll"):
            z.writestr("app/" + name, b"x")
    add_lists(buf, "app/data/modfiles/", "app/data/modfiles_portal1/")

    def opener(req, timeout):
        resp = io.BytesIO(buf.getvalue())
        resp.headers = {}
        return resp

    monkeypatch.setattr(paths, "EXTRA_MOD_FOLDERS", ("modfiles_portal1",))
    monkeypatch.setattr(paths, "data_dir", lambda: tmp_path)
    monkeypatch.setattr(paths, "bundled_mod_dir", lambda: tmp_path / "none" / "modfiles")
    assert paths.missing_mod_folders() == ["modfiles", "modfiles_portal1"]
    rel = ReleaseInfo("v9.0.0", "", False, "", "a.zip", "http://x", 0, None, "")
    download_and_stage(rel, tmp_path, opener=opener, mod=False, launcher_to=tmp_path / "new")
    assert not (tmp_path / "modfiles").exists() and not (tmp_path / "modfiles_portal1").exists()
    download_and_stage(rel, tmp_path, opener=opener, launcher_to=tmp_path / "new")
    assert read_version(tmp_path / "modfiles") == read_version(tmp_path / "modfiles_portal1") == "v9.0.0"
    assert paths.missing_mod_folders() == []


def test_update_keeps_the_mod_number(tmp_path, monkeypatch):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("app/portal_vr_complete.exe", b"exe")
        for folder, number in (("modfiles", "0.8.2"), ("modfiles_portal1", "0.1.0")):
            z.writestr(f"app/data/{folder}/bin/d3d9.dll", b"x")
            z.writestr(f"app/data/{folder}/info.json", json.dumps({"tag": "v0.0.0", "version": number}))
    add_lists(buf, "app/data/modfiles/", "app/data/modfiles_portal1/")

    def opener(req, timeout):
        resp = io.BytesIO(buf.getvalue())
        resp.headers = {}
        return resp

    monkeypatch.setattr(paths, "EXTRA_MOD_FOLDERS", ("modfiles_portal1",))
    rel = ReleaseInfo("v9.0.0", "", False, "", "a.zip", "http://x", 0, None, "")
    download_and_stage(rel, tmp_path, opener=opener)
    for folder, number in (("modfiles", "0.8.2"), ("modfiles_portal1", "0.1.0")):
        assert read_version(tmp_path / folder) == "v9.0.0"
        assert read_mod_version(tmp_path / folder) == number
