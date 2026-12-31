"""The launcher's code, the hidden release line and skipping what didn't change."""
import importlib.util
import json
import subprocess
from pathlib import Path

import pytest

from pvr import core as core_mod
from pvr.updater import ReleaseInfo, read_line

TOOL = Path(__file__).resolve().parents[2] / "tools" / "build_release.py"
spec = importlib.util.spec_from_file_location("build_release", TOOL)
build_release = importlib.util.module_from_spec(spec)
spec.loader.exec_module(build_release)


def release(tag, line=None):
    return ReleaseInfo(tag, tag, False, "", "PortalVRComplete.zip", "u", 1, None, "p", line or {})


def test_the_description_carries_what_the_launcher_reads():
    text = build_release.description("0.8.3", "0.8.2", "0.1.0", "0.1.0", True, "7f3a9c21", "gun", "ignored", "button")
    assert "Portal 2 mod: 0.8.3 - updated - gun" in text
    assert "Portal 1 mod: 0.1.0 - unchanged\n" in text
    assert "Launcher: updated - button" in text
    assert read_line(text) == {"launcher": "7f3a9c21", "portal2": "0.8.3", "portal1": "0.1.0"}
    assert read_line("no line") == {}


def test_line_endings_of_licence_files_do_not_count(tmp_path):
    names = ("COPYING", "THIRD_PARTY_NOTICES.md")
    for name in names:
        (tmp_path / name).write_bytes(b"one\ntwo\n")
    before = build_release.fingerprint(tmp_path)
    for name in names:
        (tmp_path / name).write_bytes(b"one\r\ntwo\r\n")
    assert build_release.fingerprint(tmp_path) == before


def test_fingerprint_ignores_version_and_line_endings(tmp_path):
    init = tmp_path / "launcher" / "pvr" / "__init__.py"
    init.parent.mkdir(parents=True)
    init.write_bytes(b'__version__ = "6.0.0"\n__build__ = ""\nX = 1\n')
    first = build_release.fingerprint(tmp_path)
    init.write_bytes(b'__version__ = "6.1.0"\r\n__build__ = "abc"\r\nX = 1\r\n')
    assert build_release.fingerprint(tmp_path) == first
    init.write_bytes(b'__version__ = "6.1.0"\n__build__ = "abc"\nX = 2\n')
    assert build_release.fingerprint(tmp_path) != first


@pytest.mark.parametrize("answer, expected", [("", "0.8.3"), ("k", "0.8.2"), ("1.0.0", "1.0.0")])
def test_the_mod_version_prompt(monkeypatch, answer, expected):
    answers = iter([answer, "note"])
    monkeypatch.setattr("builtins.input", lambda prompt="": next(answers))
    assert build_release.ask_mod("Portal 2", "0.8.2", "0.8.2", ["L4D2VR/hooks.cpp"])[0] == expected


@pytest.mark.parametrize("line, launcher, mod", [
    ({}, True, True),                                                       # no line: as before
    ({"launcher": "same", "portal2": "0.8.2", "portal1": "0.1.0"}, False, False),
    ({"launcher": "new", "portal2": "0.8.2", "portal1": "0.1.0"}, True, False),
    ({"launcher": "same", "portal2": "0.8.2", "portal1": "0.2.0"}, False, True),
])
def test_only_what_changed_is_offered(tmp_path, monkeypatch, line, launcher, mod):
    monkeypatch.setattr(core_mod, "__build__", "same")
    monkeypatch.setattr(core_mod, "__version__", "6.1.0")
    core = core_mod.LauncherCore()
    for folder, number in (("modfiles", "0.8.2"), ("modfiles_portal1", "0.1.0")):
        (tmp_path / folder / "bin").mkdir(parents=True)
        (tmp_path / folder / "bin" / "d3d9.dll").write_bytes(b"x")
        (tmp_path / folder / "info.json").write_text(json.dumps({"tag": "v6.1.0", "version": number}))
    monkeypatch.setattr(core, "source_dir", lambda g=None: tmp_path / (g or core.game).mod_folder)
    core.latest_release = release("v6.2.0", line)
    core.latest_launcher = release("launcher-v6.2.0", line)
    assert core.launcher_update_available() == launcher
    assert core.update_available() == mod
    core._remember_version()
    assert core.shown_version() == ("6.2.0" if line.get("launcher") == "same" else "6.1.0")


def test_a_changed_openvr_dll_is_reported_but_not_a_rebuilt_d3d9(tmp_path, monkeypatch):
    def git(*args):
        subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@t", *args], cwd=tmp_path, check=True,
                       capture_output=True)
    mod = tmp_path / "modfiles"
    (mod / "bin").mkdir(parents=True)
    for name in ("bin/d3d9.dll", "bin/openvr_api.dll", "info.json"):
        (mod / name).write_text("old")
    git("init")
    git("add", "-A")
    git("commit", "-m", "release")
    for name in ("bin/d3d9.dll", "bin/openvr_api.dll", "info.json"):
        (mod / name).write_text("new")
    monkeypatch.setattr(build_release, "ROOT", tmp_path)
    assert build_release.changed_since_release("modfiles") == ["modfiles/bin/openvr_api.dll"]


@pytest.mark.parametrize("current, released, answer, expected", [
    ("6.0.0", "6.0.0", "", "6.0.1"), ("6.0.0", "6.0.0", "K", "6.0.0"), ("6.0.0", "6.0.0", "v7.0.0", "7.0.0"),
    ("6.0.1", "6.0.0", "", "6.0.1"),                                        # raised by an earlier, unfinished build
])
def test_the_project_version_prompt(monkeypatch, current, released, answer, expected):
    monkeypatch.setattr("builtins.input", lambda prompt="": answer)
    assert build_release.ask_project(current, released) == expected


def test_changed_files_are_found_without_git(tmp_path, monkeypatch):
    def write(name, data):
        (tmp_path / name).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / name).write_bytes(data)

    write("L4D2VR/hooks.cpp", b"one\n")
    write("modfiles/VR/config.txt", b"a")
    write("modfiles_portal1/VR/config.txt", b"a")
    monkeypatch.setattr(build_release, "ROOT", tmp_path)
    monkeypatch.setattr(build_release, "MODDIR", tmp_path / "modfiles")
    monkeypatch.setattr(build_release, "P1DIR", tmp_path / "modfiles_portal1")
    old = build_release.snapshot()

    write("L4D2VR/hooks.cpp", b"one\r\n")                                    # only line endings: not a change
    write("L4D2VR/Release/hooks.obj", b"built")                              # build output: not a change
    write("modfiles_portal1/bin/d3d9.dll", b"built")
    write("modfiles_portal1/VR/config.txt", b"b")
    write("modfiles_portal1/VR/new.txt", b"n")
    new = build_release.snapshot()
    assert build_release.differences(old["modfiles"], new["modfiles"]) == []
    assert build_release.differences(old["modfiles_portal1"], new["modfiles_portal1"]) == [
        "changed modfiles_portal1/VR/config.txt", "added   modfiles_portal1/VR/new.txt"]


def test_one_games_code_does_not_count_for_the_other():
    code = b"a\n#ifdef P2VR_PORTAL1\none\n#else\ntwo\n#endif\n#ifndef P2VR_PORTAL1\nthree\n#endif\nb"
    assert build_release.one_game(code, False) == b"a\ntwo\nthree\nb"
    assert build_release.one_game(code, True) == b"a\none\nb"
    assert build_release.seen_by("modfiles", "L4D2VR/portal1/hooks_portal1.cpp", code) is None
    assert build_release.seen_by("modfiles_portal1", "L4D2VR/hooks.cpp", code) is None
