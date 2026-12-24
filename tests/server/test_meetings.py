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
    from kiste.apps.meetings import store
    monkeypatch.setattr(store, "MAX_PIECE", 100)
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


def test_a_box_sees_its_own_meetings(api):
    for n, device in enumerate(("kiste-1", "kiste-2", "")):
        api.post(f"/api/box/meetings/2026122{n}-1/meta.json?device={device}", content=b'{"t":%d}' % (100 + n))
    def seen(device):
        return [m["id"] for m in api.get(f"/api/box/meetings?device={device}").json()["meetings"]]
    assert seen("kiste-1") == ["20261222-1", "20261220-1"] and seen("kiste-2") == ["20261222-1", "20261221-1"]
    assert len(seen("")) == 3
    assert api.get("/api/box/meetings", headers={"Authorization": "Bearer wrong"}).status_code == 401


def test_the_list_fits_into_the_box(api):
    for n in range(50):
        api.post(f"/api/box/meetings/20261224-1336{n:02}-88d1/meta.json", content=b'{"t":%d}' % (1798115768 + n))
    r = api.get("/api/box/meetings")
    assert len(r.json()["meetings"]) == 40 and r.json()["meetings"][0]["t"] == 1798115817 and len(r.content) < 8000
