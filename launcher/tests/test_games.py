# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Portal beside Portal 2: each game has its own folder, mod files, settings and launch."""
import json
import shutil
from pathlib import Path

import pytest

from conftest import add_lists
from pvr import checksums
from pvr import paths, steam
from pvr.core import LauncherCore
from pvr.games import PORTAL1, PORTAL2
from pvr.installer import CONFIG_REL, ModState
from pvr.settings import Settings
from pvr.updater import ReleaseInfo

from test_core import fake_procs, launched_text, wait

ROOT = Path(__file__).resolve().parents[2]


@pytest.fixture
def portal_dir(tmp_path) -> Path:
    g = tmp_path / "Portal"
    (g / "bin").mkdir(parents=True)
    (g / "portal" / "custom").mkdir(parents=True)
    (g / "portal" / "custom" / "readme.txt").write_text("vanilla")
    (g / "hl2.exe").write_text("")
    return g


@pytest.fixture
def portal_source(mod_source) -> Path:
    """Beside Portal 2's mod files, as in a build. The big textures are cut down: only the file list matters."""
    dst = mod_source.parent / PORTAL1.mod_folder
    shutil.copytree(ROOT / PORTAL1.mod_folder, dst)
    for f in dst.rglob("*.vtf"):
        f.write_bytes(f.name.encode())
    return dst


@pytest.fixture
def core(game_dir, mod_source, portal_dir, portal_source, monkeypatch):
    monkeypatch.setattr(paths, "bundled_mod_dir", lambda: mod_source)
    monkeypatch.setattr("pvr.steam.find_portal2", lambda: None)
    monkeypatch.setattr("pvr.steam.find_game", lambda game: None)
    fake_procs(monkeypatch)
    c = LauncherCore()
    assert c.set_game_path(str(game_dir))[0]
    c.select_game("portal1")
    assert c.set_game_path(str(portal_dir))[0]
    return c


def do(core, started):
    assert started
    wait(core)
    core.invalidate_status()


def test_game_folders_are_not_mixed_up(game_dir, portal_dir):
    assert steam.normalize_game_dir(portal_dir / "bin", PORTAL1) == portal_dir
    assert steam.normalize_game_dir(portal_dir, PORTAL2) is None
    assert steam.normalize_game_dir(game_dir, PORTAL1) is None


def test_the_choice_is_remembered_and_odd_values_fall_back(core):
    assert Settings.load()[0].game == "portal1"
    Settings.file_path().write_text(json.dumps({"game": "half-life"}))
    assert Settings.load()[0].game == "portal2"


def test_settings_from_before_portal_still_load(isolated_data_dir):
    Settings.file_path().write_text(json.dumps({"portal2_path": "X", "launch_options": "-insecure -mine"}))
    s = Settings.load()[0]
    assert (s.game, s.portal2_path, s.launch_options) == ("portal2", "X", "-insecure -mine")
    assert "-insecure" in s.launch_options_portal1


def test_install_play_switch_remove(core, game_dir, portal_dir, portal_source):
    assert core.status(force=True).state == ModState.NOT_INSTALLED
    do(core, core.install())
    st = core.status(force=True)
    assert st.state == ModState.INSTALLED and st.mod_version == checksums.read_info(portal_source)["version"]
    assert (portal_dir / "bin" / "d3d9.dll").is_file()
    assert not (portal_dir / "info.json").exists()
    assert not (game_dir / "bin" / "d3d9.dll").exists()            # Portal 2 untouched

    do(core, core.switch(False))
    assert core.status(force=True).state == ModState.DISABLED
    assert not (portal_dir / "bin" / "d3d9.dll").exists()

    do(core, core.play())                                          # switches it back on first
    out = launched_text(portal_dir)
    assert "hl2.exe" in out and "-steam -game portal" in out and "-insecure" in out

    do(core, core.uninstall())
    assert core.status(force=True).state == ModState.NOT_INSTALLED
    assert not (portal_dir / "VR").exists()
    assert (portal_dir / "portal" / "custom" / "readme.txt").read_text() == "vanilla"
    assert not (portal_dir / "portal" / "custom" / "hdportalgun").exists()


def test_starting_through_steam_uses_portals_number(core, monkeypatch):
    urls = []
    monkeypatch.setattr("pvr.procs.open_url", lambda url: urls.append(url) or True)
    do(core, core.install())
    core.update_setting("launch_mode_portal1", "steam")
    do(core, core.play())
    assert urls[0].startswith("steam://run/400//")


def test_each_game_keeps_its_own_vr_settings_and_launch_options(core, game_dir, portal_dir):
    for key, folder, value in (("portal1", portal_dir, "0.11"), ("portal2", game_dir, "0.22")):
        core.select_game(key)
        do(core, core.install())
        cfg = folder / CONFIG_REL
        cfg.write_text(cfg.read_text().replace("TurnSpeed=0.15", f"TurnSpeed={value}"))
        core.update_setting(core.launch_options_key(), f"-insecure -{key}")
    for key in ("portal1", "portal2"):
        core.select_game(key)
        do(core, core.uninstall())
    for key, folder, value in (("portal1", portal_dir, "0.11"), ("portal2", game_dir, "0.22")):
        core.select_game(key)
        do(core, core.install())
        assert f"TurnSpeed={value}" in (folder / CONFIG_REL).read_text()
        assert core.launch_options() == f"-insecure -{key}"


def test_a_file_dropped_by_an_update_does_not_stay_behind(core, portal_dir, portal_source):
    extra = portal_source / "portal" / "custom" / "old" / "gone.txt"
    extra.parent.mkdir(parents=True)
    extra.write_text("old")
    do(core, core.install())
    assert (portal_dir / "portal" / "custom" / "old" / "gone.txt").is_file()
    shutil.rmtree(extra.parent)
    do(core, core.install())
    assert not (portal_dir / "portal" / "custom" / "old" / "gone.txt").exists()


def test_an_update_reaches_every_game_the_mod_is_in(core, mod_source, portal_source, game_dir, portal_dir, monkeypatch):
    for key in ("portal2", "portal1"):
        core.select_game(key)
        do(core, core.install())
    core.latest_release = ReleaseInfo("v99.0.0", "", False, "", "", "u", 0, None, "")

    def fake_download(release, dest, *a, **k):
        k["before_swap"]({"modfiles": True, "modfiles_portal1": True})
        for folder in (mod_source, portal_source):
            (folder / "bin" / "d3d9.dll").write_bytes(b"new build " + folder.name.encode())
    monkeypatch.setattr("pvr.core.download_and_stage", fake_download)
    do(core, core.update_mod())
    assert (game_dir / "bin" / "d3d9.dll").read_bytes() == b"new build " + mod_source.name.encode()
    assert (portal_dir / "bin" / "d3d9.dll").read_bytes() == b"new build " + portal_source.name.encode()


def test_missing_portal_files_are_offered_once(core, portal_source):
    shutil.rmtree(portal_source)
    core.invalidate_status()
    assert core.status(force=True).state == ModState.NO_SOURCE
    assert core.install_action() is None
    assert core.update_action()[0] == "get_files"


@pytest.mark.parametrize("key", ["portal2", "portal1"])
@pytest.mark.parametrize("in_game", [True, False])
def test_missing_files_look_the_same_for_both_games(core, mod_source, portal_source, key, in_game):
    core.select_game(key)
    if in_game:
        do(core, core.install())
    shutil.rmtree(mod_source if key == "portal2" else portal_source)
    core.invalidate_status()
    assert core.status(force=True).state == ModState.NO_SOURCE
    assert core.install_action() is None
    assert core.update_action() == ("get_files", "Download mod files")
    core.select_game("portal1" if key == "portal2" else "portal2")
    assert core.update_action() is None              # only on the tab of the game that misses them


def test_only_the_mod_with_a_new_number_is_reinstalled(core, mod_source, portal_source, game_dir, portal_dir,
                                                      monkeypatch):
    import io
    import json
    import zipfile
    from pvr import updater

    for source in (mod_source, portal_source):
        checksums.write(source)             # released copies have a list
    for key in ("portal2", "portal1"):
        core.select_game(key)
        do(core, core.install())
    before = (portal_dir / "bin" / "d3d9.dll").read_bytes()
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:                     # both DLLs rebuilt, only Portal 2's number raised
        z.writestr("portal_vr_complete.exe", b"exe")
        for name, source, number in (("modfiles", mod_source, "9.9.9"), ("modfiles_portal1", portal_source, None)):
            number = number or checksums.read_info(source)["version"]
            for f in source.rglob("*"):
                if f.is_file() and f.name not in checksums.INFO_FILES:
                    data = b"rebuilt" if f.name == "d3d9.dll" else f.read_bytes()
                    z.writestr(f"data/{name}/{f.relative_to(source).as_posix()}", data)
            z.writestr(f"data/{name}/info.json", json.dumps({"tag": "v99.0.0", "version": number}))
    add_lists(buf, "data/modfiles/", "data/modfiles_portal1/")

    def opener(url, timeout, _opener=None):
        resp = io.BytesIO(buf.getvalue())
        resp.headers = {}
        return resp

    monkeypatch.setattr(updater, "_open", opener)
    checked = []
    monkeypatch.setattr(core, "_refuse_if_game_running", lambda g=None: checked.append(g.key))
    core.latest_release = ReleaseInfo("v99.0.0", "", False, "", "a.zip", "u", 0, None, "")
    core.latest_launcher = None
    do(core, core.update_mod())
    assert (game_dir / "bin" / "d3d9.dll").read_bytes() == b"rebuilt"
    assert (portal_dir / "bin" / "d3d9.dll").read_bytes() == before
    assert set(checked) == {"portal2"}                       # Portal may stay open
    assert not core.update_available()
    core.select_game("portal1")
    assert core.status(force=True).state == ModState.INSTALLED


def test_an_open_game_stops_the_update_before_the_download(core, monkeypatch):
    from pvr import updater

    core.select_game("portal2")
    do(core, core.install())
    fake_procs(monkeypatch, portal2=True)
    asked = []
    monkeypatch.setattr(updater, "_open", lambda *a, **k: asked.append(a))
    core.latest_release = ReleaseInfo("v99.0.0", "", False, "", "a.zip", "u", 0, None, "", {"portal2": "9.9.9"})
    core.latest_launcher = None
    do(core, core.update_mod())
    assert not asked
    assert "close it first" in core.last_message().text


@pytest.mark.parametrize("included", [["modfiles"], ["modfiles_portal1"], []])
@pytest.mark.parametrize("launcher", [False, True])
def test_a_release_without_a_game_is_not_offered_again(core, mod_source, portal_source, monkeypatch, included,
                                                       launcher):
    import io
    import zipfile
    from pvr import selfupdate, updater

    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        z.writestr("portal_vr_complete.exe", b"exe")
        for name in included:
            z.writestr(f"data/{name}/bin/d3d9.dll", b"new")
    add_lists(buf, "data/modfiles/", "data/modfiles_portal1/")

    def opener(url, timeout, _opener=None):
        resp = io.BytesIO(buf.getvalue())
        resp.headers = {}
        return resp

    monkeypatch.setattr(updater, "_open", opener)
    monkeypatch.setattr(selfupdate, "supported", lambda: True)
    monkeypatch.setattr(selfupdate, "start", lambda new: None)
    old_tags = {f: updater.read_version(f) for f in (mod_source, portal_source)}
    core.latest_release = ReleaseInfo("v99.0.0", "", False, "", "a.zip", "u", 0, None, "")
    core.latest_launcher = (ReleaseInfo("launcher-v99.0.0", "", False, "", "a.zip", "u", 0, None, "")
                            if launcher else None)
    do(core, core.update_mod())
    assert not core.manual_update_page
    assert not core.update_available()
    for name, source in (("modfiles", mod_source), ("modfiles_portal1", portal_source)):
        if name not in included:                             # untouched, apart from the note
            assert updater.read_version(source) == old_tags[source]
            assert updater.read_checked(source) == "v99.0.0"
    core.latest_release = ReleaseInfo("v99.1.0", "", False, "", "a.zip", "u", 0, None, "")
    assert core.update_available()                           # a later release is offered again


@pytest.mark.parametrize("newer_launcher", [False, True])
def test_no_mod_files_at_all_says_download_on_both_tabs(core, mod_source, portal_source, newer_launcher):
    from pvr.updater import ReleaseInfo
    mk = lambda tag: ReleaseInfo(tag, tag, False, "", "m.zip", "u", 1, None, "")
    shutil.rmtree(mod_source)
    shutil.rmtree(portal_source)
    core.latest_release = mk("v99.0.0")
    core.latest_launcher = mk("launcher-v99.0.0") if newer_launcher else None
    core.invalidate_status()
    assert not core.update_available()                       # no mod files, so nothing to update
    for key in ("portal2", "portal1"):
        core.select_game(key)
        assert core.update_action() == ("get_files", "Download mod files")
