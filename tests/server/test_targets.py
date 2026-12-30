"""The files that say what is special about writing into a program: docs/targets.md."""
import re
import tomllib
from pathlib import Path

import pytest
from fastapi.testclient import TestClient

from kiste import targets
from kiste.api import create_app
from kiste.targets import BUILTIN, Targets, Wrong

GUIDE = Path(__file__).parents[2] / "docs/targets.md"


def own(tmp_path, **files) -> Targets:
    (tmp_path / "targets").mkdir(exist_ok=True)
    for name, text in files.items():
        (tmp_path / "targets" / f"{name}.toml").write_text(text, encoding="utf-8")
    return Targets(tmp_path / "targets")


def find(there: Targets, system: str, name: str) -> dict:
    return next(t for t in there.for_app(system) if t["id"] == name)


@pytest.mark.parametrize("path", sorted(BUILTIN.glob("*.toml")), ids=lambda p: p.stem)
def test_the_built_in_ones_are_right(path):
    t = targets.read(path)
    assert t.id in ("browser",) or t.instructions or t.behavior
    assert set(Targets(Path("none")).all()) == {p.stem for p in BUILTIN.glob("*.toml")}


def test_the_example_of_the_guide(tmp_path):
    """Whoever copies it gets something that works: nano, in a terminal."""
    nano = re.search(r"```toml\n(# extensions/targets/nano\.toml.*?)```", GUIDE.read_text(encoding="utf-8"), re.S)[1]
    there = own(tmp_path, nano=nano)
    for system in ("mac", "windows"):
        ids = [t["id"] for t in there.for_app(system)]
        assert ids.index("nano") < ids.index("terminal") and ids[-1] == ""
        t, terminal = find(there, system, "nano"), find(there, system, "terminal")
        assert t["programs"] == terminal["programs"] and t["title"] == ["nano"]
        assert t["behavior"] == terminal["behavior"] | {"one_line": False}


def test_every_key_is_in_the_guide():
    guide = GUIDE.read_text(encoding="utf-8")
    keys = [*targets.SHAPE, *targets.MATCH, *targets.WRITE, *targets.BEHAVIOR, *targets.TEST]
    assert not [k for k in keys if f"`{k}`" not in guide and f"`[{k}]`" not in guide and f"`[[{k}]]`" not in guide]
    for block in re.findall(r"```toml\n(.*?)```", guide, re.S):
        tomllib.loads(block)


def test_own_ones_win_and_count_at_once(tmp_path):
    there = own(tmp_path)
    assert "slack.exe" in find(there, "windows", "slack")["programs"]
    own(tmp_path, slack='[match]\nwindows = "mine.exe"\n[behavior]\ncopy = "ctrl+c"\n[behavior.windows]\ncopy = "ctrl+shift+c"')
    assert find(there, "windows", "slack") == {"id": "slack", "programs": ["mine.exe"], "title": [], "behavior": {"copy": "ctrl+shift+c"}}
    assert "slack" not in [t["id"] for t in there.for_app("mac")], "it is not there on this system"


def test_from_the_general_to_the_special(tmp_path):
    there = own(tmp_path, general='[write]\ninstructions = "One."\n[behavior]\nspace_after = false', windows='[write]\ninstructions = "Two."',
                a='name = "A"\n[match]\nmac = "a"\nwindows = "a.exe"\n[write]\ninstructions = "Three."', b='based_on = "a"\n[match]\ntitle = "b"\n[write]\nrewrite = true')
    text, free = there.writing("b", "windows")
    assert re.findall("One|Two|Three", text) == ["One", "Two", "Three"] and free
    assert there.writing("a", "mac") == ("The text goes into A. What counts there:\nOne.\nThree.", False)
    assert there.writing("", "mac")[0] == there.writing("gone", "mac")[0] == there.writing("../a", "mac")[0] == "What counts there:\nOne."
    assert there.for_app("mac")[-1] == {"id": "", "programs": [], "title": [], "behavior": {"space_after": False}}


@pytest.mark.parametrize("text,says", [
    ("[match", "no TOML"), ("[match]\nmac = 1", "match.mac"), ('nmae = "x"', "unknown nmae"), ("", "recognise"), ('[match]\ntitle = ""', "match.title"),
    ('[match]\nmac = "a"\n[behavior]\npaste = "strg+v"', "strg+v"), ('[match]\nmac = "a"\n[behavior]\none_line = "yes"', "one_line"),
    ('[match]\nmac = "a"\n[behavior]\none_line = 1', "one_line"), ('[match]\nmac = "a"\n[behavior.mac.mac]\ncopy = "a"', "unknown mac"),
    ('[match]\nmac = "a"\n[behavior]\nselection = "all"', "auto"), ('[match]\nmac = "a"\n[[test]]\nexpect = "a"', "say"), ('[match]\nmac = "a"\n[[test]]\nsay = "a"', "expect"),
    ('match = "a"', "match"), ('[match]\nmac = "a"\n[write]\nrewrite = "no"', "rewrite")])
def test_a_mistake_is_named_and_does_no_harm(tmp_path, caplog, text, says):
    there = own(tmp_path, mine=text)
    with pytest.raises(Wrong, match=re.escape(says)):
        targets.read(tmp_path / "targets/mine.toml")
    assert "slack" in there.all() and "mine" not in there.all() and "mine.toml" in caplog.text


def test_based_on_something_that_is_not_there(tmp_path):
    there = own(tmp_path, a='based_on = "b"\n[match]\ntitle = "a"', b='based_on = "a"\n[match]\ntitle = "b"', c='based_on = "gone"\n[match]\ntitle = "c"')
    assert {"a", "b", "c"}.isdisjoint(t["id"] for t in there.for_app("mac")) and there.writing("a", "mac") == ("", False)


def test_the_app_fetches_them(w):
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    out = api.get("/api/targets", params={"os": "windows"}).json()["targets"]
    assert out[-1]["id"] == "" and "instructions" not in out[0]
    assert TestClient(create_app(w.server)).get("/api/targets").status_code == 401
