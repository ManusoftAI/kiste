"""Meetings arrive from the box in pieces."""
import pytest

from test_api import api  # noqa: F401 (fixture)

BASE = "/api/box/meetings/20261224-133608-88d1"


def test_pieces_arrive_whole_and_may_come_twice(api):
    folder = api.w.server.settings.data / "meetings/20261224-133608-88d1"
    for name, body in (("meta.json", b'{"t":1}'), ("000.opus", b"half"), ("000.opus", b"whole" * 1000), ("end.json", b"{}")):
        assert api.post(f"{BASE}/{name}", content=body).json() == {"ok": True}
    assert sorted(p.name for p in folder.iterdir()) == ["000.opus", "end.json", "meta.json"]
    assert (folder / "000.opus").read_bytes() == b"whole" * 1000


def test_too_large_leaves_what_was_there(api, monkeypatch):
    from kiste import meetings
    monkeypatch.setattr(meetings, "MAX_PIECE", 100)
    assert api.post(f"{BASE}/001.opus", content=b"x" * 100).status_code == 200
    assert api.post(f"{BASE}/001.opus", content=b"y" * 101).status_code == 413
    files = list((api.w.server.settings.data / "meetings/20261224-133608-88d1").iterdir())
    assert [f.name for f in files] == ["001.opus"] and files[0].read_bytes() == b"x" * 100


@pytest.mark.parametrize("path", ["../000.opus", "a/x.sh", "a/000.opus.tmp", "%2e%2e/000.opus", "a/..%2f..%2fbox.json",
                                  "A_b/000.opus", "-a/000.opus", "a/0000.opus"])
def test_nothing_else_can_be_written(api, path):
    before = sorted(api.w.server.settings.data.rglob("*"))
    assert api.post(f"/api/box/meetings/{path}", content=b"x").status_code in (400, 404, 405)
    assert sorted(api.w.server.settings.data.rglob("*")) == before


def test_only_with_the_token(api):
    assert api.post(f"{BASE}/000.opus", content=b"x", headers={"Authorization": "Bearer wrong"}).status_code == 401
