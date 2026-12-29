# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
import io
import json
import zipfile

from pvr import paths
from pvr.components import mod_label, read_mod_version
from pvr.installer import Installer, list_mod_files
from pvr.updater import ReleaseInfo, download_and_stage, read_version


def test_label_and_file(tmp_path):
    assert read_mod_version(tmp_path) == ""
    (tmp_path / "mod_version.json").write_text(json.dumps({"version": "0.8.1"}))
    assert read_mod_version(tmp_path) == "0.8.1"
    assert mod_label("v5.5.0", "0.8.1") == "0.8.1"
    assert mod_label("v0.8.0") == "0.8.0"       # files from before 5.5.0
    assert mod_label("v5.5.0") == "" and mod_label(None) == ""


def test_number_is_recorded_but_not_installed(mod_source, game_dir, tmp_path):
    (mod_source / "mod_version.json").write_text(json.dumps({"version": "0.8.1"}))
    inst = Installer(mod_source, game_dir, data_dir=tmp_path / "idata")
    inst.install()
    assert "mod_version.json" not in list_mod_files(mod_source)
    assert not (game_dir / "mod_version.json").exists()
    assert inst.status().mod_version == "0.8.1"
    (mod_source / "mod_version.json").write_text(json.dumps({"version": "0.9.0"}))
    (mod_source / "version.json").write_text(json.dumps({"tag": "v9.0.0"}))
    assert inst.status().mod_version == "0.8.1"     # still what is in the game


def test_update_keeps_other_games_and_notices_missing_ones(tmp_path, monkeypatch):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for name in ("portal_vr_complete.exe", "data/modfiles/bin/d3d9.dll", "data/modfiles_portal1/bin/d3d9.dll"):
            z.writestr("app/" + name, b"x")

    def opener(req, timeout):
        resp = io.BytesIO(buf.getvalue())
        resp.headers = {}
        return resp

    monkeypatch.setattr(paths, "EXTRA_MOD_FOLDERS", ("modfiles_portal1",))
    monkeypatch.setattr(paths, "data_dir", lambda: tmp_path)
    monkeypatch.setattr(paths, "bundled_mod_dir", lambda: tmp_path / "none" / "modfiles")
    assert paths.missing_mod_folders() == ["modfiles_portal1"]
    rel = ReleaseInfo("v9.0.0", "", False, "", "a.zip", "http://x", 0, None, "")
    download_and_stage(rel, tmp_path, opener=opener, mod=False, launcher_to=tmp_path / "new")
    assert read_version(tmp_path / "modfiles_portal1") == "v9.0.0"
    assert not (tmp_path / "modfiles").exists()
    assert paths.missing_mod_folders() == []
