"""Brains other than Claude: Codex and everything that speaks the interface of OpenAI."""
import http.server
import json
import threading
import time
from types import SimpleNamespace

import pytest

from kiste import registry
from kiste.adapters.brain.openai_compatible import Thoughts
from kiste.contracts import BrainError, Capabilities, Done, Say, Turn, Working
from kiste.lang import de
from kiste.settings import Settings
from kiste.speech import SentenceStream

SID = "01a29da9-11b9-7640-9dc8-564ef5eba87d"
HOUSE = "Das ist ein ganzer Satz über das Haus. "


# ------------------------------------------------------------------ whole sentences from single words

@pytest.mark.parametrize("step", [1, 3, 7, 1000])
def test_sentences_are_never_torn(step):
    text = "Am 9. Januar um acht kommt Dr. Maier. Das passt gut! " + HOUSE * 12 + "Ende"
    stream, out = SentenceStream(de), []
    for i in range(0, len(text), step):
        out += stream.feed(text[i:i + step])
    out += stream.rest()
    assert " ".join(out) == text and stream.rest() == []
    if step < 10:
        assert out[0] == "Am 9. Januar um acht kommt Dr. Maier.", "the first sentence comes alone and early"
        assert all(len(x) >= 160 for x in out[1:-1]) and len(out) > 3


@pytest.mark.parametrize("pieces,want", [
    (["<thi", "nk>Hm, ", "drei?</th", "ink>\n\nEs ist drei."], "\n\nEs ist drei."),
    (["", "\n", "Hallo <think>"], "\nHallo <think>"), (["<", "b>"], "<b>"), (["<think>nie fertig"], "")])
def test_thoughts_are_not_spoken(pieces, want):
    thoughts = Thoughts()
    assert "".join(map(thoughts.drop, pieces)) == want


# ------------------------------------------------------------------ OpenAI and compatible

def chunk(text=None, **more):
    return {"choices": [{"delta": {"content": text} if text is not None else {}, **more}]}


END = [chunk(finish_reason="stop"), "[DONE]"]


@pytest.fixture
def model():
    """A model server. `events` are sent one by one; numbers are pauses; `status` and `body` for errors."""
    m = SimpleNamespace(events=[], status=200, body="", seen=[], broken_pipe=threading.Event())

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            m.seen.append((self.path, self.headers.get("Authorization"), body))
            self.send_response(m.status)
            self.end_headers()
            try:
                self.wfile.write(m.body.encode())
                for e in m.events:
                    if isinstance(e, (int, float)):
                        time.sleep(e)
                        continue
                    self.wfile.write(f": comment\n\ndata: {e if isinstance(e, str) else json.dumps(e)}\n\n".encode())
            except OSError:
                m.broken_pipe.set()

        def log_message(self, *_a):
            pass
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, args=(0.02,), daemon=True).start()
    m.url = f"http://127.0.0.1:{server.server_port}/v1/"
    m.brain = lambda **env: registry.load("brain", "openai-compatible", Settings(
        {"KISTE_OPENAI_COMPATIBLE_URL": m.url, "KISTE_OPENAI_COMPATIBLE_MODEL": "tiny", **env})).instance
    yield m
    server.shutdown()
    server.server_close()


def test_model_answers_and_gets_the_conversation(model):
    model.events = [chunk(role="x"), {"choices": []}, *map(chunk, ["Es ist ", "drei Uhr", ". Und ", "sonnig", "."]), *END]
    turn = Turn("Und jetzt?", "Sprich kurz.", history=(("Hallo", "Hi"),))
    assert list(model.brain(KISTE_OPENAI_COMPATIBLE_KEY="k").ask(turn)) == [Say("Es ist drei Uhr."), Say("Und sonnig."), Done()]
    path, key, body = model.seen[0]
    assert (path, key, body["model"], body["stream"]) == ("/v1/chat/completions", "Bearer k", "tiny", True)
    assert [(x["role"], x["content"]) for x in body["messages"]] == [
        ("system", "Sprich kurz."), ("user", "Hallo"), ("assistant", "Hi"), ("user", "Und jetzt?")]
    list(model.brain().ask(turn))
    assert model.seen[1][1] is None, "no key, no header"


def test_short_texts_without_thinking(model):
    model.events = [chunk("Gut."), *END]
    brain = model.brain()
    assert list(brain.quick("Korrigiere.", lambda: ("gud", 5))) == [Say("Gut."), Done()]
    assert model.seen[0][2]["reasoning_effort"] == "none" and "reasoning_effort" not in (list(brain.ask(Turn("Hallo"))) and model.seen[1][2])
    model.events = [3, chunk("Gut."), *END]
    with pytest.raises(BrainError) as e:
        list(brain.quick("", lambda: ("gud", 0.2)))
    assert e.value.kind == "timeout", "nobody waits longer than that"


def test_a_server_that_does_not_know_how(model):
    model.status, model.body = 400, '{"error": {"message": "Unknown parameter: reasoning_effort"}}'
    brain = model.brain()
    for _ in range(2):
        with pytest.raises(BrainError):
            list(brain.quick("", lambda: ("gud", 5)))
    assert ["reasoning_effort" in body for _, _, body in model.seen] == [True, False, False], "asked once, then remembered"


@pytest.mark.parametrize("status,body,kind", [
    (429, '{"error": {"code": "insufficient_quota", "message": "You exceeded your current quota"}}', "limit"),
    (402, '{"error": {"message": "Insufficient credits"}}', "limit"), (401, '{"error": {"message": "bad key"}}', "failed"),
    (404, '{"error": "model not found"}', "failed"), (500, "<html>oops", "failed")])
def test_model_refuses(model, status, body, kind):
    model.status, model.body = status, body
    with pytest.raises(BrainError, match=str(status)) as e:
        list(model.brain(KISTE_OPENAI_COMPATIBLE_KEY="very-secret").ask(Turn("Hallo")))
    assert e.value.kind == kind and "very-secret" not in str(e.value)


def test_model_breaks_off(model):
    """What was finished is spoken, then the error."""
    for events, kind in (([chunk(HOUSE + "Und dann ")], "failed"),
                         ([chunk(HOUSE + "Und dann "), {"error": {"code": 429, "message": "rate limit"}}], "limit")):
        model.events, got = events, []
        with pytest.raises(BrainError) as e:
            for event in model.brain().ask(Turn("Hallo")):
                got.append(event)
        assert e.value.kind == kind and got[0] == Say(HOUSE.strip())


def test_model_too_slow_or_away(model):
    model.events = [chunk("Moment"), 1.5, *END]
    started = time.monotonic()
    brain = model.brain(KISTE_OPENAI_COMPATIBLE_TIMEOUT="1")
    brain.timeout = 0.3
    with pytest.raises(BrainError) as e:
        list(brain.ask(Turn("Hallo")))
    assert e.value.kind == "timeout" and time.monotonic() - started < 1.2
    with pytest.raises(BrainError) as e:
        list(model.brain(KISTE_OPENAI_COMPATIBLE_URL="http://127.0.0.1:9/v1").ask(Turn("Hallo")))
    assert e.value.kind == "failed" and "127.0.0.1:9" in str(e.value)


def test_model_is_stopped_when_nobody_listens(model):
    model.events = [chunk(HOUSE * 2 + "Und noch mehr "), *[0.02, chunk("x" * 50000)] * 100]
    answer = model.brain().ask(Turn("Hallo"))
    assert isinstance(next(answer), Say)
    answer.close()
    assert model.broken_pipe.wait(3)


def test_model_needs_a_name_and_openai_a_key(model):
    assert model.brain().ready() and not model.brain(KISTE_OPENAI_COMPATIBLE_MODEL="").ready()
    openai = {"KISTE_OPENAI_COMPATIBLE_URL": "https://api.openai.com/v1"}
    assert not model.brain(**openai).ready() and model.brain(**openai, KISTE_OPENAI_COMPATIBLE_KEY="k").ready()
    with pytest.raises(ValueError, match="not an address"):
        model.brain(KISTE_OPENAI_COMPATIBLE_URL="localhost:11434")


# ------------------------------------------------------------------ Codex: output recorded from version 0.179

def item(kind, state="completed", **more):
    return {"type": f"item.{state}", "item": {"id": "item_1", "type": kind, **more}}


START = {"type": "thread.started", "thread_id": SID}
WARNING = item("error", message="Model metadata for `x` not found.", severity="warning")
TOOL = {"command": "/bin/bash -lc ls", "aggregated_output": "", "exit_code": None, "status": "in_progress"}
HIT = "You’ve hit your usage limit. Upgrade to Pro (https://chatgpt.com/explore/pro) or try again at 5:33 AM."


def codex(tmp_path, *events, end="", **env):
    out = "\n".join(e if isinstance(e, str) else json.dumps(e) for e in events)
    program = tmp_path / "codex"
    program.write_text(f"#!/bin/sh\nprintf '%s\\0' \"$@\" > {tmp_path}/argv\ncat <<'X'\n{out}\nX\n{end}\n")
    program.chmod(0o755)
    return registry.load("brain", "codex", Settings({
        "KISTE_CODEX_PROGRAM": str(program), "KISTE_CODEX_FOLDER": str(tmp_path), **env})).instance


def argv(tmp_path):
    return (tmp_path / "argv").read_text().split("\0")[:-1]


def test_codex_answers_and_works(tmp_path):
    brain = codex(tmp_path, START, WARNING, {"type": "turn.started"}, item("agent_message", text="Moment, ich schaue nach."),
                  item("command_execution", "started", **TOOL), item("command_execution", **TOOL),
                  item("agent_message", text="Fertig."), {"type": "turn.completed", "usage": {}})
    assert list(brain.ask(Turn("--und weiter?", 'Sprich "kurz".\nZeile zwei'))) == [
        Say("Moment, ich schaue nach."), Working("command_execution"), Say("Fertig."), Done(SID)]
    args = argv(tmp_path)
    assert args[-2:] == ["--", "--und weiter?"], "what was said is never an option"
    assert args[args.index("--sandbox") + 1] == "read-only" and "resume" not in args
    import tomllib
    assert tomllib.loads(args[-3])["developer_instructions"] == 'Sprich "kurz".\nZeile zwei'


def test_codex_goes_on(tmp_path):
    brain = codex(tmp_path, START, item("agent_message", text="Ja."), KISTE_CODEX_MODEL="m", KISTE_CODEX_SANDBOX="workspace-write")
    assert list(brain.ask(Turn("Hallo", session=SID)))[-1] == Done(SID)
    assert argv(tmp_path)[-4:] == ["resume", SID, "--", "Hallo"] and "workspace-write" in argv(tmp_path)
    list(brain.ask(Turn("Hallo", session=SID, fork=True)))
    assert argv(tmp_path)[-4:] == ["fork", SID, "--", "Hallo"]
    list(brain.ask(Turn("Hallo", fork=True)))
    assert "fork" not in argv(tmp_path)
    with pytest.raises(ValueError, match="codex.sandbox"):
        codex(tmp_path, KISTE_CODEX_SANDBOX="yolo")


def test_old_codex_cannot_copy_a_session(tmp_path):
    """The answer comes all the same, in a new one."""
    brain = codex(tmp_path, end=f"echo \"error: unexpected argument '{SID}' found\" >&2; exit 2")
    with pytest.raises(BrainError) as e:
        list(brain.ask(Turn("Hallo", session=SID, fork=True)))
    assert e.value.kind == "session_lost"


@pytest.mark.parametrize("events,end,kind", [
    ([START, {"type": "error", "message": HIT}, {"type": "turn.failed", "error": {"message": HIT}}], "exit 1", "limit"),
    ([START, {"type": "turn.failed", "error": {"message": '{"error": {"message": "kaputt"}}'}}], "exit 1", "failed"),
    ([], f"echo 'Error: thread/resume failed: no rollout found for thread id {SID} (code -32600)' >&2; exit 1", "session_lost"),
    ([], "echo 'Not logged in' >&2; exit 1", "failed"), ([START], "exec sleep 20", "timeout")])
def test_codex_fails(tmp_path, events, end, kind):
    brain = codex(tmp_path, *events, end=end)
    brain.timeout = 0.4 if kind == "timeout" else 10
    with pytest.raises(BrainError) as e:
        list(brain.ask(Turn("Hallo", session=SID)))
    assert e.value.kind == kind


# ------------------------------------------------------------------ what a brain is told depends on what it can do

@pytest.mark.parametrize("can,tools,talk_only", [
    (Capabilities(sessions=True, tools=True), True, False), (Capabilities(isolated=True), False, True),
    (Capabilities(web=True, isolated=True), False, False)])
def test_instructions_fit_the_brain(world, can, tools, talk_only):
    """A model that can only talk was told to say "one moment, I will check the calendar", and made up the rest."""
    server = world(brains={"owner": can, "kids": Capabilities(can.sessions, can.tools, can.web, True)}).server
    for profile in (server.owner, server.kids):
        assert (de.TALK_ONLY in profile.instructions) == talk_only
    assert ("Werkzeugaufruf" in server.owner.instructions) == tools == ("Kindermodus" in server.owner.instructions)


def test_owner_with_a_brain_without_memory(world):
    """The server remembers for it, until a new conversation."""
    w = world(brains={"owner": Capabilities()})
    w.heard, w.answer = "Ich heiße Alex.", ["Hallo Alex."]
    w.ask()
    w.heard = "Wie heiße ich?"
    assert w.ask()["status"] == "done" and w.turns[-1].history == (("Ich heiße Alex.", "Hallo Alex."),)
    w.heard = "Neues Gespräch. Wer bin ich?"
    w.ask()
    assert w.turns[-1].history == ()
    w.heard = "Und?"
    w.ask()
    assert [q for q, _ in w.turns[-1].history] == ["Wer bin ich?"], "the old conversation must not come back"
