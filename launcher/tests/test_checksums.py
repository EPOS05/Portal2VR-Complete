# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
import io
import json
import shutil
import zipfile

import pytest

from test_updater import build_zip, server   # noqa
from test_updater import release as served_release
from pvr import checksums, paths
from pvr.installer import InstallError, Installer, ModState, list_mod_files
from pvr.updater import ReleaseInfo, UpdateError, download_and_stage


def test_a_missing_or_changed_file_is_noticed(mod_source):
    assert checksums.damaged(mod_source) == []                      # no list: counts as whole
    checksums.write(mod_source)
    assert checksums.usable(mod_source)
    assert checksums.FILE not in list_mod_files(mod_source)
    (mod_source / "VR" / "config.txt").write_text("edited=1")      # settings may be edited
    assert checksums.damaged(mod_source) == []
    (mod_source / "bin" / "openvr_api.dll").unlink()
    assert checksums.damaged(mod_source) == ["bin/openvr_api.dll"]
    (mod_source / checksums.FILE).write_text("{broken")
    assert checksums.damaged(mod_source) == [checksums.FILE]


def test_damaged_source_counts_as_missing(isolated_data_dir, monkeypatch, tmp_path, mod_source):
    monkeypatch.setattr(paths, "bundled_mod_dir", lambda: tmp_path / "none" / "modfiles")
    copy = paths.downloaded_mod_dir()
    shutil.copytree(mod_source, copy)
    checksums.write(copy)
    assert "modfiles" not in paths.missing_mod_folders()
    (copy / "bin" / "openvr_api.dll").unlink()
    assert "modfiles" in paths.missing_mod_folders()


def test_installed_mod_still_works_and_is_not_stripped(mod_source, game_dir, tmp_path):
    checksums.write(mod_source)
    inst = Installer(mod_source, game_dir, data_dir=tmp_path / "d")
    inst.install()
    (mod_source / "bin" / "openvr_api.dll").unlink()
    assert inst.status().state == ModState.INSTALLED
    with pytest.raises(InstallError, match="damaged"):
        inst.install()
    assert (game_dir / "bin" / "openvr_api.dll").is_file()
    inst.set_enabled(False)
    assert inst.status().state == ModState.DISABLED


def release(data):
    info = ReleaseInfo("v9.0.0", "", False, "", "x.zip", "http://x/zip", len(data), None, "")

    def opener(req, timeout):
        resp = io.BytesIO(data)
        resp.headers = {}
        return resp
    return info, opener


def bundle(files):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        for name, data in files.items():
            z.writestr("data/modfiles/" + name, data)
        z.writestr("portal_vr_complete.exe", "exe")
    return buf.getvalue()


def folder(root, dll):
    (root / "bin").mkdir(parents=True)
    (root / "bin" / "d3d9.dll").write_bytes(dll)
    (root / "bin" / "openvr_api.dll").write_bytes(b"vr")
    (root / "info.json").write_text(json.dumps({"version": "1.0.0"}))
    checksums.write(root)
    return root


def files_of(root):
    return {p.relative_to(root).as_posix(): p.read_bytes() for p in root.rglob("*") if p.is_file()}


def test_same_number_keeps_a_whole_copy_but_replaces_a_damaged_one(tmp_path):
    new = folder(tmp_path / "new", b"rebuilt")
    info, opener = release(bundle(files_of(new)))
    current = folder(tmp_path / "dest" / "modfiles", b"old build")
    download_and_stage(info, tmp_path / "dest", opener=opener)
    assert (current / "bin" / "d3d9.dll").read_bytes() == b"old build"
    (current / "bin" / "openvr_api.dll").unlink()
    download_and_stage(info, tmp_path / "dest", opener=opener)
    assert (current / "bin" / "d3d9.dll").read_bytes() == b"rebuilt"
    assert checksums.damaged(current) == []


def test_incomplete_download_changes_nothing(tmp_path):
    files = files_of(folder(tmp_path / "new", b"new"))
    del files["bin/openvr_api.dll"]
    info, opener = release(bundle(files))
    current = folder(tmp_path / "dest" / "modfiles", b"old build")
    with pytest.raises(UpdateError, match="incomplete"):
        download_and_stage(info, tmp_path / "dest", opener=opener)
    assert (current / "bin" / "d3d9.dll").read_bytes() == b"old build"


def test_damaged_files_are_told_apart_from_missing_ones(isolated_data_dir, monkeypatch, tmp_path, mod_source):
    monkeypatch.setattr(paths, "bundled_mod_dir", lambda: tmp_path / "none" / "modfiles")
    assert "modfiles" not in paths.damaged_mod_folders()            # nothing there: just missing
    copy = paths.downloaded_mod_dir()
    shutil.copytree(mod_source, copy)
    checksums.write(copy)
    assert "modfiles" not in paths.damaged_mod_folders()
    (copy / "bin" / "d3d9.dll").unlink()                            # even without the DLL it is a repair
    assert "modfiles" in paths.damaged_mod_folders()


def test_a_deleted_list_is_noticed(mod_source):
    checksums.write(mod_source)
    (mod_source / checksums.FILE).unlink()
    assert checksums.damaged(mod_source) == [checksums.FILE]
    (mod_source / "info.json").unlink()                              # both gone: nothing left to tell
    assert checksums.damaged(mod_source) == []


def test_only_listed_files_are_installed(mod_source, game_dir, tmp_path):
    checksums.write(mod_source)
    (mod_source / "bin" / "foreign.dll").write_bytes(b"foreign")
    inst = Installer(mod_source, game_dir, data_dir=tmp_path / "d")
    inst.install()
    assert not (game_dir / "bin" / "foreign.dll").exists()
    assert inst.status().state == ModState.INSTALLED


def test_own_mod_without_d3d9_installs_and_is_kept(mod_source, game_dir, tmp_path):
    for name in (checksums.INFO,):
        (mod_source / name).unlink(missing_ok=True)
    (mod_source / "bin" / "d3d9.dll").unlink()
    assert checksums.own_mod(mod_source) and checksums.usable(mod_source)
    inst = Installer(mod_source, game_dir, data_dir=tmp_path / "d")
    inst.install()
    assert inst.status().state == ModState.INSTALLED
    inst.uninstall()
    assert inst.status().state == ModState.NOT_INSTALLED


def test_empty_folder_is_not_a_mod(tmp_path):
    assert not checksums.usable(tmp_path) and not checksums.own_mod(tmp_path)
    assert not checksums.usable(tmp_path / "nothing")


@pytest.mark.parametrize("keep", [(), ("modfiles",)])
def test_update_leaves_kept_folders_alone(server, tmp_path, keep):
    mine = tmp_path / "dest" / "modfiles"
    mine.mkdir(parents=True)
    (mine / "mine.txt").write_text("mine")
    z = build_zip()
    download_and_stage(served_release(server, z), tmp_path / "dest", keep=keep)
    assert (mine / "mine.txt").is_file() == bool(keep)


def test_clutter_is_not_a_mod(tmp_path):
    for name in ("desktop.ini", "Thumbs.db", ".gitkeep"):
        (tmp_path / name).write_bytes(b"x")
    assert not checksums.has_mod(tmp_path)
    (tmp_path / "readme.txt").write_bytes(b"x")
    assert checksums.has_mod(tmp_path)
    assert [p.name for p in checksums.mod_files(tmp_path)] == ["readme.txt"]


def test_a_list_without_info_json_counts_as_damaged(tmp_path):
    (tmp_path / "bin").mkdir()
    (tmp_path / "bin" / "d3d9.dll").write_bytes(b"mod")
    checksums.write(tmp_path)
    assert checksums.damaged(tmp_path) == []
    (tmp_path / "info.json").unlink()
    assert checksums.damaged(tmp_path) == [checksums.INFO]
    assert not checksums.usable(tmp_path) and not checksums.own_mod(tmp_path)
