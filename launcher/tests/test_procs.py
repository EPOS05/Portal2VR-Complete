# Portal VR Complete. Copyright (C) 2026 EPOS05
# SPDX-License-Identifier: GPL-3.0-only
"""Portal shares hl2.exe with other games, so only the one from its folder counts."""
import pytest

from pvr import procs


@pytest.mark.parametrize("where, running", [
    (["{portal}/hl2.exe"], True),
    (["{other}/hl2.exe"], False),
    (["{other}/hl2.exe", "{portal}/hl2.exe"], True),
    ([None], True),                     # can't be read: assume it could be Portal
])
def test_only_hl2_from_portals_folder_is_portal(tmp_path, monkeypatch, where, running):
    portal, other = tmp_path / "Portal", tmp_path / "Portal 2 copy" / "Half-Life 2"
    paths = [p and p.format(portal=portal, other=other) for p in where]
    monkeypatch.setattr(procs, "running_process_names", lambda: {"hl2.exe"})
    monkeypatch.setattr(procs, "running_paths", lambda name: paths)
    assert procs.snapshot(str(portal))["portal1"] is running


def test_a_folder_with_a_similar_name_is_not_portals(tmp_path, monkeypatch):
    monkeypatch.setattr(procs, "running_process_names", lambda: {"hl2.exe"})
    monkeypatch.setattr(procs, "running_paths", lambda name: [str(tmp_path / "Portal 2" / "hl2.exe")])
    assert not procs.snapshot(str(tmp_path / "Portal"))["portal1"]


def test_without_a_portal_folder_any_hl2_counts(monkeypatch):
    monkeypatch.setattr(procs, "running_process_names", lambda: {"hl2.exe"})
    assert procs.snapshot()["portal1"]
