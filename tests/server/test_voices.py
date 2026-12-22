"""Who is speaking? Sorting the voices, and the kids mode."""
import json
import os
import subprocess
import time

import pytest

from kiste.adapters.brain import claude_container
from kiste.contracts import Done, Say, Turn
from kiste.settings import Settings
from kiste.voices import FOREIGN

OWNER, KID = (0.8, 3.0), (0.1, 3.0)
SHORT, TINY = (None, 0.6), (None, 0.0)


def recording(w, job):
    return (w.jobs.dir(job["id"]) / "input.wav").exists()


def diary(w):
    return [json.loads(x) for x in w.kids.diary._today().read_text().splitlines()]


def test_owner_reaches_claude(w):
    j = w.ask(OWNER)
    assert (j["who"], j["status"], j["answer"]) == ("owner", "done", "Es ist drei Uhr.")
    assert w.calls == [("owner", "Wie spät ist es?")] and recording(w, j)
    assert w.state.load()["session_id"] == "sitzung-1"


def test_kid_gets_helper_only(w):
    w.ask(OWNER)
    before = w.state.load()
    j = w.ask(KID)
    assert (j["who"], j["status"]) == ("kids", "done")
    assert [c[0] for c in w.calls] == ["kids"]
    assert not recording(w, j), "the recording of a child is deleted"
    assert w.state.load() == before, "the owner's conversation is not touched"


@pytest.mark.parametrize("score,who", [(0.4, "owner"), (0.399, "kids"), (-0.1, "kids")])
def test_threshold(w, score, who):
    assert w.ask((score, 3.0))["who"] == who


@pytest.mark.parametrize("voice,who", [
    ((0.03, 0.95), "kids"), ((0.0, 0.85), "kids"),   # a short greeting once passed as the owner
    ((0.24, 0.5), "kids"), ((0.4, 0.5), "owner"), ((0.6, 0.9), "owner"),
    ((0.3, 0.7), "short"),                           # unclear: whoever spoke last for sure counts
    ((0.35, 0.4), "short"), ((0.7, 0.4), "short"), ((0.1, 0.4), "unclear"),
])
def test_short_recordings_are_checked(w, voice, who):
    w.ask(OWNER)
    j = w.ask(voice)
    assert j["who"] == who
    assert [c[0] for c in w.calls] == {"kids": ["kids"], "unclear": []}.get(who, ["owner"])
    assert ("Stimme nicht geprüft" in str(w.calls)) == (who == "short")


def test_owner_is_recognised_in_a_short_sentence(w):
    assert w.ask((0.6, 0.7))["who"] == "owner", "without a conversation it used to say 'too short'"
    w.ask(KID)
    assert w.ask((0.6, 0.7))["who"] == "owner"


def test_unsure_short_after_short_stranger(w):
    w.ask(OWNER)
    w.ask((0.03, 0.9))
    assert w.ask((0.3, 0.7))["who"] == "kids" and w.ask((0.1, 0.4))["who"] == "kids"


def test_one_strange_word_asks_for_a_sentence(w):
    w.ask(OWNER)
    assert w.ask((0.1, 0.4))["error"] == w.lang.TOO_SHORT


def test_short_reply_in_owners_conversation(w):
    w.ask(OWNER)
    j = w.ask(SHORT)
    assert j["who"] == "short" and "Stimme nicht geprüft" in w.calls[0][1]


def test_short_reply_after_kid_never_owner(w):
    w.ask(OWNER)
    w.ask(KID)
    assert w.ask(SHORT)["who"] == "kids"
    w.ask(OWNER)
    assert w.ask(SHORT)["who"] == "short", "the owner has taken over again"


def test_short_without_conversation(w):
    j = w.ask(SHORT)
    assert (j["who"], j["status"], j["error"]) == ("unclear", "error", w.lang.TOO_SHORT) and not w.calls


def test_short_reply_expires(w):
    w.ask(OWNER)
    old = time.time() - w.server.voices.short_reply_min * 60 - 5
    w.server.voices.file.write_text(json.dumps({"owner": old}))
    w.state.save({"session_id": "s", "last_used": old})
    assert w.ask(SHORT)["who"] == "unclear"


def test_short_cannot_start_new_conversation(w):
    w.ask(OWNER)
    assert w.ask(SHORT, new=True)["who"] == "unclear"


@pytest.mark.parametrize("voice", [RuntimeError("kaputt"), TINY])
def test_unverifiable_is_never_owner(w, voice):
    w.ask(OWNER)
    j = w.ask(voice)
    assert j["who"] == "unclear" and j["status"] == "error" and not w.calls


def test_without_kids_token_strangers_are_rejected(w):
    w.kids.brain.is_ready = False
    j = w.ask(KID)
    assert (j["who"], j["error"]) == ("reject", w.lang.UNKNOWN_VOICE) and not w.calls


def test_kid_error_reveals_nothing(w):
    w.error = RuntimeError("jemand@geheim /home/jemand")
    j = w.ask(KID)
    assert j["status"] == "error" and j["error"] == w.lang.KIDS_FAILED
    assert "geheim" not in json.dumps(j)
    assert len(diary(w)) == 1, "failed questions count, too"


def test_kid_limit(w):
    w.kids.diary.limit = 2
    w.ask(KID)
    w.ask(KID)
    j = w.ask(KID)
    assert j["answer"] == w.lang.KIDS_LIMIT and not w.calls
    assert w.ask(OWNER)["status"] == "done", "the owner has no limit"


def test_kid_follow_up_and_new_conversation(w):
    w.heard = "Warum ist der Himmel blau?"
    w.ask(KID)
    w.heard = "Und nachts?"
    w.ask(KID)
    assert "Warum ist der Himmel blau?" in w.calls[0][1]
    state = w.state.load()
    w.heard = "Neues Gespräch"
    w.ask(KID)
    assert not w.calls and w.state.load() == state
    w.heard = "Was ist ein Wal?"
    w.ask(KID)
    assert w.calls[0][1] == "Was ist ein Wal?"


def test_kid_log_for_parents(w):
    w.heard, w.answer = "Was ist ein Wal?", ["Ein Säugetier."]
    w.ask(KID)
    (line,) = diary(w)
    assert (line["question"], line["answer"]) == ("Was ist ein Wal?", "Ein Säugetier.")


def test_cut_notes_never_cross_voices(w):
    a = w.ask(OWNER)
    w.jobs.update(a["id"], part_texts=["Erstens.", "Geheimer Rest."])
    kid = w.ask(KID, cut={"job": a["id"], "heard": 1})
    assert "Geheimer Rest" not in w.calls[0][1]
    w.ask(OWNER, cut={"job": kid["id"], "heard": 0})
    assert "Geheimer Rest" in w.calls[0][1], "the owner learns it with the next question"
    assert "Säugetier" not in w.calls[0][1]


def test_purge_only_old_foreign(w):
    own, kid, fresh = w.ask(OWNER), w.ask(KID), w.ask(KID)
    for j in (own, kid):
        w.jobs.save({**w.jobs.load(j["id"]), "created": "2026-01-01T00:00:00+00:00"})
    old = w.kids.diary.folder / "2026-01-01.jsonl"
    old.write_text("{}\n")
    w.kids.diary.purge(w.jobs.folder, FOREIGN)
    assert not old.exists() and len(diary(w)) == 2
    assert [w.jobs.dir(j["id"]).exists() for j in (own, kid, fresh)] == [True, False, True]


@pytest.fixture
def container(tmp_path):
    return claude_container.create(Settings({"VOICE_DATA": str(tmp_path), "VOICE_KIDS_TOKEN": "kids-token",
                                             "VOICE_CLAUDE_BIN": "/bin/true"}))


def test_container_has_no_session(container, monkeypatch):
    """`kiste.check` found it: the name of a session that no longer exists. And it is stopped when nobody listens any more."""
    stopped = []

    def run(*_):
        try:
            yield Say("Hi")
            yield Done("gone")
        finally:
            stopped.append(1)
    monkeypatch.setattr(claude_container._claude, "run", run)
    assert list(container.ask(Turn("?"))) == [Say("Hi"), Done()]
    events = container.ask(Turn("?"))
    next(events)
    stopped.clear()
    events.close()
    assert stopped


def test_container_is_locked_down(container):
    cmd = container.command(Turn("--dangerously-skip-permissions"), "n")
    text = " ".join(cmd)
    for flag in ("--read-only", "--cap-drop ALL", "no-new-privileges", "--user 65534:65534", "--pull never",
                 "--tools WebSearch --allowedTools WebSearch", "--strict-mcp-config", "--no-session-persistence"):
        assert flag in text, flag
    mounts = [cmd[i + 1] for i, a in enumerate(cmd) if a == "-v"]
    assert len(mounts) == 2 and all(m.endswith(":ro") for m in mounts)
    assert not any(a in ("--privileged", "--network", "--net", "--mount") or "docker.sock" in a for a in cmd)
    assert "kids-token" not in text, "the token is never on the command line"
    assert cmd[-2:] == ["--", "--dangerously-skip-permissions"], "what was said is never an option"


def test_token_stays_out_of_environment(monkeypatch):
    monkeypatch.setenv("VOICE_KIDS_TOKEN", "x")
    monkeypatch.setenv("KISTE_OPENAI_KEY", "y")
    s = Settings.from_environment()
    assert (s.str("claude_container.token"), s.str("openai.key")) == ("x", "y")
    assert not {"VOICE_KIDS_TOKEN", "KISTE_OPENAI_KEY"} & set(os.environ)
    monkeypatch.setenv("KISTE_TOKEN", "z")
    assert Settings.from_environment().str("token") == "z" and "KISTE_TOKEN" not in os.environ


def test_timeout_kills_container(container, monkeypatch):
    killed = []
    monkeypatch.setattr(subprocess, "run", lambda a, **k: killed.append(a))

    def run(cmd, cwd, timeout, usage, env, on_kill):
        assert env["CLAUDE_CODE_OAUTH_TOKEN"] == "kids-token"
        on_kill()
        yield from ()
    monkeypatch.setattr(claude_container._claude, "run", run)
    list(container.ask(Turn("Hallo")))
    assert killed[0][:2] == ["docker", "kill"]


def test_kids_brain_must_be_isolated(world):
    with pytest.raises(ValueError, match="isolated"):
        world(KISTE_KIDS_BRAIN="claude-code")


def test_check_without_a_learned_voice_says_so(w):
    """Not "too short": nobody would find out why every question is refused."""
    w.profile.unlink()
    j = w.ask(TINY)
    assert (j["who"], j["error"]) == ("unclear", w.lang.NO_VOICE_LEARNED) and not w.calls


def test_measuring_works_without_a_learned_voice(world):
    w = world(VOICE_SPEAKER="log")
    w.profile.unlink()
    assert w.ask(TINY)["status"] == "done"


def test_container_only_on_linux(container, monkeypatch):
    """It starts the Claude Code of this computer inside a Linux container: that of a Mac does not run there."""
    monkeypatch.setattr("sys.platform", "linux")
    assert container.ready()
    monkeypatch.setattr("sys.platform", "darwin")
    assert not container.ready()


@pytest.mark.parametrize("mode,learned,warned", [("on", False, True), ("on", True, False), ("log", False, False)])
def test_start_warns_without_a_learned_voice(world, monkeypatch, caplog, mode, learned, warned):
    w = world(VOICE_SPEAKER=mode)
    monkeypatch.setattr("speaker.extractor", lambda: None)
    if not learned:
        w.profile.unlink()
    w.server.load_models()
    assert ("no voice is learned" in caplog.text) == warned
