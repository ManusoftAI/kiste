"""From the pieces of a meeting to who said what."""
import json
import os
import time
from pathlib import Path
from dataclasses import replace

import numpy as np
import pytest

import speaker
from kiste.apps.meetings import speakers, store
from kiste.apps.meetings.store import clock
from kiste.apps.meetings.transcript import paragraphs

from test_api import api  # noqa: F401 (fixture)

RATE = 16000


def talk(*parts):
    """Every person is one height of tone: (person, seconds), person None = silence."""
    return np.concatenate([np.zeros(int(s * RATE), np.float32) if p is None else
                           (0.01 * np.sin(np.arange(int(s * RATE)) * 2 * np.pi * 200 * (p + 1) / RATE)).astype(np.float32)
                           for p, s in parts])


def tone(samples):
    f = np.abs(np.fft.rfft(samples * np.hanning(len(samples))))
    return round(f.argmax() * RATE / len(samples) / 200) - 1


def fake_network(window):
    """Like the real one: numbers the voices anew in every window."""
    out, seen = np.zeros((len(window) // speakers.FRAME, 7), np.float32), []
    for i in range(len(out)):
        piece = window[max(0, i - 2) * speakers.FRAME:(i + 3) * speakers.FRAME]
        if np.abs(window[i * speakers.FRAME:(i + 1) * speakers.FRAME]).max() < 0.1:
            out[i, 0] = 1
            continue
        k = tone(piece)
        if k not in seen:
            seen.append(k)
        out[i, 1 + min(seen.index(k), 2)] = 1
    return out


def fake_print(samples):
    return np.eye(8, dtype=np.float32)[min(max(tone(samples), 0), 7)]


def test_finds_who_speaks_when():
    said = [(2, 4), (None, 1), (0, 6), (None, 1), (2, 5), (None, 2), (1, 7), (None, 1), (0, 4)]
    turns, prints = speakers.turns(talk(*said), fake_network, fake_print)
    assert [t[2] for t in turns] == [0, 1, 0, 2, 1], "counted in the order they speak"
    at, truth = 0.0, []
    for p, s in said:
        if p is not None:
            truth.append((at, at + s))
        at += s
    for (start, end, _), (a, b) in zip(turns, truth):
        assert abs(start - a) < 0.15 and abs(end - b) < 0.15
    assert [int(prints[k].argmax()) for k in range(3)] == [2, 0, 1]


@pytest.mark.parametrize("samples", [np.zeros(0, np.float32), np.zeros(RATE, np.float32), talk((None, 30))])
def test_silence_has_no_speakers(samples):
    assert speakers.turns(samples, fake_network, fake_print) == ([], {})


def test_one_word_in_a_short_recording():
    turns, prints = speakers.turns(talk((None, 1), (3, 1)), fake_network, fake_print)
    assert len(turns) == 1 and list(prints) == [0]


def test_somebody_who_hardly_speaks_makes_no_new_person():
    turns, prints = speakers.turns(talk((0, 8), (None, 1), (1, 1), (None, 1), (0, 8)), fake_network, fake_print)
    assert len(prints) == 1 and len(turns) == 3


def test_told_apart_in_one_window_is_never_the_same_person():
    prints = np.array([[1, 0], [1, 0], [1, 0]], np.float32)
    apart = np.zeros((3, 3), bool)
    apart[0, 1] = apart[1, 0] = True
    label = speakers.group(prints, np.ones(3), apart)
    assert label[0] != label[1] and label[2] in (label[0], label[1])


def test_runs():
    on = np.array([0, 1, 1, 0, 1, 0, 0, 0, 1], bool)
    assert speakers.runs(on, 2) == [(1, 5), (8, 9)] and speakers.runs(on[:0], 2) == []


def test_paragraphs_and_clock():
    assert paragraphs([(0, 5, 0), (5.1, 5.2, 1), (6, 9, 0), (12, 13, 0), (13, 14, 1)]) == [[0, 9, 0], [12, 13, 0], [13, 14, 1]]
    assert [len(paragraphs([(i * 10, i * 10 + 9.5, 0) for i in range(12)]))] == [2], "at most a minute"
    assert (clock(5), clock(65), clock(3725)) == ("0:05", "1:05", "1:02:05")


@pytest.fixture
def meeting(w, monkeypatch):
    """A meeting of 300 + 60 s that has arrived. The sound is made up, the way through the server is real."""
    from faster_whisper import audio
    sound = {"000.opus": talk((0, 8), (None, 2), (1, 280), (None, 10)), "001.opus": talk((0, 20), (None, 40))}

    def decode(path, sampling_rate=RATE):
        data = sound[Path(path).name]
        if data is None:
            raise ValueError("broken")
        return data
    monkeypatch.setattr(audio, "decode_audio", decode)
    monkeypatch.setattr(speakers, "network", lambda _models: fake_network)
    monkeypatch.setattr(speaker, "embed", fake_print)
    monkeypatch.setattr(speaker, "load_profile", lambda: {"box": np.eye(8, dtype=np.float32)[1]})
    d = w.server.apps["meetings"].store.folder / "20261224-133608-88d1"
    d.mkdir(parents=True)
    for name in sound:
        (d / name).write_bytes(b"x")
    (d / "meta.json").write_text('{"t":1798115768,"srv":1,"piece_s":300}')
    (d / "end.json").write_text("{}")
    w.dir, w.sound, w.transcripts = d, sound, w.server.apps["meetings"].transcripts
    w.store = w.server.apps["meetings"].store
    return w


def test_transcript(meeting):
    w = meeting
    assert w.transcripts.waiting() == [w.dir]
    out = w.transcripts.make(w.dir)
    assert out["speakers"] == ["Sprecher 1", "Alex"] and out["seconds"] == 360 and out["broken"] == []
    assert [s["speaker"] for s in out["said"]] == [0, 1, 0] and abs(out["said"][-1]["start"] - 300) < 0.2
    text = (w.dir / "transcript.md").read_text()
    assert "6:00 · Sprecher 1, Alex" in text and "**Alex** (0:10)  \nWie spät ist es?" in text and "**Sprecher 1** (5:0" in text
    assert w.transcripts.waiting() == [] and not (w.dir / "tries").exists()
    assert "print" not in (w.dir / "transcript.json").read_text()


def test_a_broken_piece_does_not_move_the_rest(meeting):
    meeting.sound["000.opus"] = None
    out = meeting.transcripts.make(meeting.dir)
    assert out["broken"] == ["000.opus"] and [round(s["start"]) for s in out["said"]] == [300]


def test_unknown_voice_is_not_the_owner(meeting, monkeypatch):
    monkeypatch.setattr(speaker, "load_profile", lambda: {"box": np.eye(8, dtype=np.float32)[5]})
    assert meeting.transcripts.make(meeting.dir)["speakers"] == ["Sprecher 1", "Sprecher 2"]


def test_gives_up_after_some_failures(meeting, monkeypatch):
    monkeypatch.setattr(meeting.transcripts, "_sound", lambda _d: 1 / 0)
    for n in range(store.MAX_TRIES):
        assert meeting.transcripts.waiting(), n
        with pytest.raises(ZeroDivisionError):
            meeting.transcripts.make(meeting.dir)
    assert not meeting.transcripts.waiting()


def test_questions_go_first(meeting):
    busy = [True, True]
    host = replace(meeting.transcripts.host, busy=lambda: bool(busy) and busy.pop())
    meeting.transcripts.host = host
    meeting.transcripts.make(meeting.dir)
    assert not busy


def test_starts_when_the_last_file_has_arrived(meeting, api):   # noqa: F811
    server = api.w.server
    (meeting.dir / "end.json").unlink()
    server.apps["meetings"].start()
    time.sleep(0.2)
    assert not (meeting.dir / "transcript.json").exists()
    assert api.post(f"/api/box/meetings/{meeting.dir.name}/end.json", content=b"{}").status_code == 200
    for _ in range(100):
        if (meeting.dir / "transcript.json").exists():
            break
        time.sleep(0.05)
    assert json.loads((meeting.dir / "transcript.json").read_text())["said"]


def state(w):
    found = w.server.apps["meetings"].store.overview()
    return found[0]["state"] if found else None


def test_every_state_on_the_list(meeting, monkeypatch):
    m, d = meeting.store, meeting.dir
    (d / "end.json").unlink()
    assert state(meeting) == "arriving" and m.overview()[0]["days"] == -1
    (d / "end.json").write_text('{"ms":360000,"why":"stopped"}')
    assert state(meeting) == "waiting" and not m.overview()[0]["done"]
    m.writing = d.name
    assert state(meeting) == "writing"
    m.writing = ""
    (d / "tries").write_text("5")
    assert state(meeting) == "failed"
    meeting.transcripts.make(d)
    assert m.overview() == [{"id": d.name, "t": 1798115768, "s": 360, "state": "names", "days": 7, "title": "", "done": True}]
    t = json.loads((d / "transcript.json").read_text())
    (d / "transcript.json").write_text(json.dumps({**t, "unnamed": []}))
    assert state(meeting) == "ready"
    (d / "transcript.json").write_text(json.dumps({**t, "said": []}))
    assert state(meeting) == "silent"


def age(d, days):
    then = time.time() - days * 86400
    os.utime(d / "end.json", (then, then))


def test_the_recording_goes_after_a_week_the_transcript_stays(meeting):
    d, purge = meeting.dir, meeting.store.purge
    age(d, 8)
    purge()
    assert (d / "000.opus").exists(), "no transcript yet"
    meeting.transcripts.make(d)
    age(d, 6.5)
    purge()
    assert (d / "000.opus").exists() and meeting.store.overview()[0]["days"] == 1
    age(d, 7.1)
    purge()
    assert sorted(p.name for p in d.iterdir()) == ["end.json", "meta.json", "transcript.json", "transcript.md"]
    assert meeting.store.overview()[0]["days"] == -1 and meeting.store.overview()[0]["done"]


@pytest.mark.parametrize("why", ["broken piece", "too short"])
def test_nothing_is_deleted_that_is_not_written_down(meeting, why):
    d = meeting.dir
    if why == "broken piece":
        meeting.sound["001.opus"] = None
    else:
        (d / "end.json").write_text('{"ms":400000,"why":"stopped"}')
    meeting.transcripts.make(d)
    age(d, 30)
    meeting.store.purge()
    assert (d / "000.opus").exists() and not meeting.store.overview()[0]["done"]


def test_silence_disappears_after_a_week(meeting):
    meeting.sound.update({"000.opus": talk((None, 300)), "001.opus": talk((None, 60))})
    meeting.transcripts.make(meeting.dir)
    age(meeting.dir, 6)
    meeting.store.purge()
    assert meeting.dir.exists()
    age(meeting.dir, 8)
    meeting.store.purge()
    assert not meeting.dir.exists() and meeting.store.folder.exists()
