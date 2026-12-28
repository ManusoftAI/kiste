"""Everyday use of the box, end to end. Each scenario drives a fresh server and leaves a record that must equal
tests/flow/golden/<name>.json. The assertions here say what matters; the record catches everything else."""
import json
import time
import uuid

from harness import DOUBTFUL, OWNER, STRANGER, Kiste

SCENARIOS = {}


def scenario(**env):
    def add(fn):
        SCENARIOS[fn.__name__] = (fn, env)
        return fn
    return add


def prompts(k: Kiste) -> list[str]:
    """What the agent was asked, in order."""
    return [a.get("asked") or a["argv"][-1] for a in k.notes("agent") if a.get("argv", ["kill"])[:1] != ["kill"]]


def told(k: Kiste) -> list[str]:
    """What it was told while it worked."""
    return [a["told"] for a in k.notes("agent") if "told" in a]


# ---------------------------------------------------------------- one question

@scenario()
def question_and_answer(k):
    k.reply("Es ist **drei** Uhr. Am 9. Januar um 14:30 Uhr hast du 2 Termine mit dem Server.")
    j = k.ask("Wie spät ist es?")
    assert j["status"] == "done" and j["who"] == "owner" and k.listen(j)
    for fmt in ("", "wav", "mp3"):
        status, ctype, sound = k.get(f"/api/jobs/{j['id']}/audio?format={fmt}")
        k.see(f"whole answer as {fmt or 'default'}", status, ctype, len(sound) > 200)
        status, ctype, sound = k.get(f"/api/jobs/{j['id']}/parts/1?format={fmt}")
        k.see(f"part 1 as {fmt or 'default'}", status, ctype, len(sound) > 200)


@scenario()
def phone_sends_text(k):
    k.reply("Hallo.")
    j = k.say("Hallo", source="iphone")
    k.reply("Neu.")
    k.say("Und jetzt neu", new="1")
    k.reply("Auch neu.")
    k.say("Per Adresse neu", query="&new=1&source=iphone")
    k.listen(j, fmt="")
    k.see("status", *k.get(f"/api/jobs/{j['id']}"))


@scenario()
def phone_sends_recording(k):
    k.reply("Verstanden.")
    status, _c, j = k.request("POST", "/api/say?wait=20&source=iphone", k.audio("Hallo vom Telefon"),
                              {"Content-Type": "audio/wav"})
    k.see("say", status, j)
    assert j["transcript"] == "Hallo vom Telefon" and j["done"]


@scenario()
def answer_is_spoken_while_the_agent_works(k):
    k.reply("Moment, ich schau nach.", {"tool": "Read"}, {"wait": "found"}, "Gefunden. Es sind drei Dinge.")
    j = k.ask("Such das", wait=0)
    _s, _c, n = k.get(f"/api/jobs/{j['id']}/next?after=0&wait=20")
    k.see("first part", n)
    assert n["ready"] == "yes" and n["more"] == "yes" and n["status"] == "thinking"
    k.see("nothing new yet", k.get(f"/api/jobs/{j['id']}/next?after=1&wait=0")[2])
    k.open_gate("found")
    k.wait_status(j, "done")
    assert "drei" in " ".join(k.listen(j, after=1))


@scenario()
def long_answer_loses_nothing(k):
    text = " ".join(f"Das ist Satz Nummer {i} von vielen, ca. z. B. am {i}. Mai." for i in range(1, 25))
    k.reply(text)
    j = k.ask("Erzähl viel " * 100)
    assert "24" in " ".join(k.listen(j))


@scenario()
def silent_agent_says_done(k):
    k.reply()
    j = k.ask("Mach das Licht aus")
    k.listen(j)


# ---------------------------------------------------------------- conversation

@scenario()
def conversation_goes_on(k):
    for q in ("Erstens", "Zweitens"):
        k.ask(q)
    k.edit("state.json", last_used=time.time() - 31 * 60)
    k.ask("Nach langer Pause")
    k.ask("Mit Taste neu", new="1")
    k.ask("Neues Gespräch")
    k.ask("Danach")
    k.ask("Okay, neues Thema: Wie wird das Wetter?")
    k.see("new", *k.request("POST", "/api/conversation/new"))
    k.ask("Wieder frisch")


@scenario()
def vanished_session_starts_over(k):
    k.ask("Erstens")
    k.reply({"error": "No conversation found with session ID: x"})
    k.reply("Trotzdem da.")
    assert k.ask("Zweitens")["answer"] == "Trotzdem da."


@scenario()
def open_in_terminal_is_forked(k):
    import subprocess
    k.ask("Erstens")
    sid = json.loads((k.data / "state.json").read_text())["session_id"]
    k.reply({"wait": "exit"})
    terminal = subprocess.Popen([str(k.ctl / "bin/claude"), "--resume", sid], cwd=k.tmp, env=k.env, stdout=subprocess.DEVNULL)
    while len(k.notes("agent")) < 2:
        time.sleep(0.02)
    k.ask("Zweitens")
    k.open_gate("exit")
    terminal.wait(10)
    k.ask("Drittens")


@scenario()
def something_is_added_while_the_agent_works(k):
    """The heating on 2026-12-28: "only the children's rooms" was heard three minutes later, when everything was done."""
    k.reply("Ich stelle die Heizung um.", {"tool": "Bash"}, {"listen": True}, "Gut, nur die Kinderzimmer.", "Fertig.")
    a = k.ask("Heizung auf Ferien", wait=0)
    k.see("before", k.get(f"/api/jobs/{a['id']}/next?after=0&wait=20")[2])
    b = k.ask("Nur die Kinderzimmer", wait=0, interrupted=a["id"], heard=0)
    k.wait_status(b, "done")
    assert k.listen(a, after=1) == [] and k.listen(b) == ["Hab ich, gebe ich weiter.", "Gut, nur die Kinderzimmer.", "Fertig."]
    assert len(prompts(k)) == 1 and told(k)[0].endswith("\nNur die Kinderzimmer") and "Ich stelle die Heizung um" in told(k)[0]


@scenario(KISTE_OWNER_FOLLOW_UPS="false")
def two_questions_wait_in_line(k):
    k.reply({"wait": "go"}, "Antwort eins.")
    k.reply("Antwort zwei.")
    a = k.ask("Eins", wait=0)
    b = k.ask("Zwei", wait=0)
    k.open_gate("go")
    k.wait_status(b, "done")
    assert k.listen(b) == ["Antwort zwei."] and k.listen(a) == ["Antwort eins."]


# ---------------------------------------------------------------- interrupted, late, repeated

@scenario()
def interrupted_answer_is_reported(k):
    long = "Der erste Satz ist hier zu Ende. " + "Danach kommt noch ein Satz, den niemand mehr hört. " * 4
    k.reply(long)
    a = k.ask("Erzähl")
    k.ask("Stopp, etwas anderes", interrupted=a["id"], heard=1)
    k.ask("Ganz gehört", interrupted=a["id"], heard=99)
    assert "niemand" in prompts(k)[1] and "niemand" not in prompts(k)[2]


@scenario()
def interruption_survives_a_failed_recording(k):
    k.reply("Der erste Satz ist hier zu Ende. " + "Wichtiger Rest, den niemand gehört hat, steht hier drin. " * 3)
    a = k.ask("Erzähl")
    k.ask("", interrupted=a["id"], heard=1)
    k.ask("Warum ist der Himmel blau?", pitch=STRANGER)
    k.ask("Weiter?")
    k.ask("Und weiter?")
    assert "Wichtiger Rest" in prompts(k)[2] and "Wichtiger Rest" not in prompts(k)[3]


# Where it is midday now: right after midnight "20 minutes ago" was yesterday, and the note for the model has the date, too
NOON = f"NOON{time.gmtime().tm_hour - 12:+d}"


@scenario(TZ=NOON)
def recorded_offline_and_sent_later(k):
    now = int(time.time())
    k.ask("Gerade eben", recorded_at=now - 60)
    k.ask("Vor zwanzig Minuten", recorded_at=now - 1200)
    k.ask("Vor drei Tagen", recorded_at=now - 3 * 86400)
    k.ask("Uhr war nicht gestellt", recorded_at=5)
    assert ["offline" in p for p in prompts(k)] == [False, True, True, False]


@scenario(TZ=NOON, KISTE_VOICE_NUMBERS_AS_WORDS="false")   # the time in words would be different in every record
def several_recorded_on_the_way(k):
    """Sent one after the other as soon as the box is online: one answer, and two that nobody understands do not hold it up."""
    now = int(time.time())
    k.reply("Der Einkauf ist notiert. Die Rezepte auch.")
    first, *others = [k.ask(text, pitch, wait=0, device="a", recorded_at=now - ago) for text, pitch, ago in (
        ("Einkauf planen", OWNER, 3000), ("", STRANGER, 1800), ("", STRANGER, 1800), ("Zwei Rezepte", OWNER, 1760))]
    first = k.wait_status(first, "done")
    assert k.listen(first)[-1].startswith("Zwei Aufnahmen von ") and len(prompts(k)) == 1
    assert "Einkauf planen" in prompts(k)[0] and "Zwei Rezepte" in prompts(k)[0]
    for j in others:
        j = k.wait_status(j, "done")
        assert j["answered_in"] == first["id"] and k.listen(j) == []


@scenario()
def upload_is_repeated(k):
    job_id, wav = str(uuid.uuid4()), k.audio("Nur einmal")
    for _ in range(2):
        k.see("upload", *k.upload(wav, source="box", id=job_id))
    k.see("say again", *k.request("POST", f"/api/say?id={job_id}", b"{}", {"Content-Type": "application/json"}))
    assert len(prompts(k)) == 1


@scenario()
def restart_in_the_middle(k):
    k.reply("Ich fange an.", {"wait": "never"})
    k.reply("Jetzt aber. Fertig geworden.")
    j = k.ask("Dauert länger", wait=0)
    k.see("before", k.get(f"/api/jobs/{j['id']}/next?after=0&wait=20")[2])
    k.kill()
    k.open_gate("never")   # the orphaned agent may finish now
    k.start()
    j = k.wait_status(j, "done")
    k.see("after", j)
    assert j["answer"] == "Jetzt aber. Fertig geworden."


# ---------------------------------------------------------------- who is speaking?

@scenario()
def child_asks(k):
    k.ask("Meine geheime Frage")
    k.reply("Der Himmel ist blau, weil ...", "Kannst du dir denken, warum?")
    j = k.ask("Warum ist der Himmel blau?", pitch=STRANGER)
    assert j["who"] == "kids" and k.listen(j)
    k.ask("Und nachts?", pitch=STRANGER)
    k.ask("Neues Gespräch", pitch=STRANGER)
    k.ask("Was ist ein Wal?", pitch=STRANGER)
    k.ask("Bin wieder da")
    kids = [a for a in k.notes("agent") if a["who"] == "docker"]
    mine = [a for a in k.notes("agent") if a["who"] == "claude"]
    assert len(kids) == 3 and all(a["secrets"] == ["CLAUDE_CODE_OAUTH_TOKEN"] for a in kids)
    assert not any("geheime" in x for a in kids for x in a["argv"]), "the child must never see the owner's conversation"
    assert all(a["secrets"] == [] for a in mine), "the owner's agent must not inherit the kids token"
    assert not list(k.data.glob(f"jobs/{j['id']}/input.*")), "a child's recording is deleted"


@scenario(VOICE_KIDS_LIMIT="1")
def child_reaches_the_daily_limit(k):
    k.ask("Eins", pitch=STRANGER)
    k.listen(k.ask("Zwei", pitch=STRANGER))
    k.ask("Ich habe kein Limit")
    assert len(prompts(k)) == 2


@scenario(VOICE_KIDS_TIMEOUT="1")
def child_and_a_broken_agent(k):
    k.reply({"die": "secret@example.org /home/secret"})
    k.listen(k.ask("Eins", pitch=STRANGER))
    k.reply("Also", {"wait": "never"})
    k.listen(k.ask("Zwei", pitch=STRANGER))
    k.reply()
    k.listen(k.ask("Drei", pitch=STRANGER))
    k.ask("", pitch=STRANGER)
    k.open_gate("never")
    assert "secret@" not in json.dumps(k.log)
    assert any(a["argv"][:1] == ["kill"] for a in k.notes("agent")), "the container is stopped"


@scenario(VOICE_KIDS="off")
def strangers_are_refused_without_kids_mode(k):
    j = k.ask("Wer bin ich?", pitch=STRANGER)
    k.listen(j)
    assert j["who"] == "reject" and not prompts(k)


@scenario()
def short_words(k):
    k.ask("ja", seconds=0.7, pitch=DOUBTFUL)
    k.ask("Lösch die Liste")
    j = k.ask("ja", seconds=0.7, pitch=DOUBTFUL)
    assert j["who"] == "short" and "nicht geprüft" in prompts(k)[-1]
    k.ask("nein", seconds=0.7, pitch=STRANGER)
    k.ask("ja", seconds=0.7)
    k.ask("Ich bin ein Kind", pitch=STRANGER)
    assert k.ask("ja", seconds=0.7, pitch=DOUBTFUL)["who"] == "kids"
    k.ask("hm", seconds=0.1)


@scenario(VOICE_SPEAKER="off")
def without_voice_check(k):
    assert k.ask("Egal wer", pitch=STRANGER)["who"] == "owner"


@scenario(VOICE_SPEAKER="log")
def voice_check_only_measures(k):
    assert k.ask("Nur messen", pitch=STRANGER)["who"] == "owner"


@scenario()
def broken_voice_check_never_lets_strangers_in(k):
    (k.data / "speaker-profile.json").write_text("{")
    j = k.ask("Wer bin ich?")
    k.listen(j)
    assert j["who"] == "unclear" and not prompts(k)


# ---------------------------------------------------------------- things break

@scenario(VOICE_CLAUDE_TIMEOUT="1")
def agent_fails(k):
    for steps in ([{"die": "Traceback /home/secret"}], [{"error": "You've hit your session limit · resets 3pm"}],
                  ["Ich suche.", {"wait": "never"}], [{"raw": "no json"}, "Geht wieder."]):
        k.reply(*steps)
        k.listen(k.ask("Frage"))
    k.open_gate("never")
    assert "/home/secret" not in json.dumps(k.log)


@scenario()
def agent_fails_after_the_first_sentence(k):
    k.reply("Moment.", {"wait": "heard"}, {"error": "API Error: 429"})
    j = k.ask("Frage", wait=0)
    assert k.get(f"/api/jobs/{j['id']}/next?after=0&wait=20")[2]["text"] == "Moment."
    k.open_gate("heard")
    k.wait_status(j, "error")
    assert "Kontingent" in k.listen(j)[1]


@scenario()
def nothing_understood(k):
    k.listen(k.ask(""))
    assert not prompts(k)


@scenario()
def voice_service_down_falls_back_to_piper(k):
    k.pocket.broken = True
    k.reply("Ich klinge anders.")
    j = k.ask("Hallo")
    assert j["status"] == "done" and k.notes("tts")[-1]["lib"] == "piper"
    k.pocket.broken = False
    k.reply("Wieder normal.")
    k.ask("Hallo nochmal")
    assert k.notes("tts")[-1]["lib"] == "pocket"


@scenario()
def bad_requests(k):
    k.see("nothing", *k.request("POST", "/api/ask"))
    k.see("bad id", *k.upload(k.audio("x"), id="../../etc"))
    k.see("empty recording", *k.upload(b""))
    k.see("empty text", *k.request("POST", "/api/say", b'{"text": " "}', {"Content-Type": "application/json"}))
    k.see("bad json", *k.request("POST", "/api/say", b"{", {"Content-Type": "application/json"}))
    k.see("empty body", *k.request("POST", "/api/say", b"", {"Content-Type": "audio/wav"}))
    unknown = "00000000-0000-0000-0000-000000000000"
    for path in (f"/api/jobs/{unknown}", f"/api/jobs/{unknown}/audio", f"/api/jobs/{unknown}/next",
                 f"/api/jobs/{unknown}/parts/1", "/api/jobs/x", "/api/box/firmware", "/api/box/firmware.bin", "/api/x"):
        k.see(path, *k.get(path))
        k.see(path + " without token", *k.get(path, headers={"Authorization": "Bearer wrong"}))
    k.see("token in the address", *k.get("/api/jobs?token=flow-token", headers={"Authorization": ""}))
    k.see("health is public", *k.get("/health", headers={"Authorization": ""}))
    assert not list(k.data.glob("jobs/*"))


# ---------------------------------------------------------------- other settings, box housekeeping

@scenario(VOICE_ASR="whisper", VOICE_TTS="piper", VOICE_NUMBERS="off", VOICE_CLAUDE_MODEL="opus", VOICE_CLAUDE_EFFORT="",
          VOICE_WHISPER_PROMPT="Anna, Bert")
def other_engines_and_settings(k):
    k.reply("Es sind 3 Dinge.")
    k.listen(k.ask("Was gibt es?"))


@scenario(VOICE_PITCH="0.9", VOICE_POCKET_VOICE="")
def deeper_voice(k):
    k.listen(k.ask("Hallo"), fmt="wav")


@scenario()
def usage_tile(k):
    k.reply({"limits": 0.25}, "Ja.")
    k.ask("Hallo")
    k.see("usage", *k.get("/api/box/usage"))
    k.see("refresh", k.get("/api/box/usage?refresh=1")[2]["name"])
    for _ in range(300):
        if (u := k.get("/api/box/usage")[2])["limits"][0]["used"] == 0.11:
            break
        time.sleep(0.02)
    k.see("refreshed", u)


@scenario()
def box_reports_itself(k):
    k.see("status", *k.request("POST", "/api/box/status?bat=80&mv=3900&charging=1&screen=on&state=idle&rssi=-60&uptime=5"
                                       "&version=v1&icc=200&bssid=02:00:00:00:00:01&ch=6"))
    for _ in range(2):
        k.see("log", *k.request("POST", "/api/box/log?boot=ab12&pos=0&uptime=5&version=v1", b"line 1\n\nline 2\n"))
    k.see("log too large", *k.request("POST", "/api/box/log", b"x" * 70000))


@scenario()
def missed_answers_are_listed(k):
    a = k.ask("Eins")
    time.sleep(1.1)   # the list is sorted by full seconds
    b = k.ask("Zwei", pitch=STRANGER)
    k.see("all", *k.get("/api/jobs"))
    k.see("brief", *k.get("/api/jobs?limit=20&brief=1"))
    k.see("last one", *k.get("/api/jobs?limit=1"))
    k.see("none since", *k.get("/api/jobs?since=2099-01-01"))
    assert [j["id"] for j in k.get("/api/jobs")[2]] == [a["id"], b["id"]] and OWNER != STRANGER


# ---------------------------------------------------------------- another language

@scenario(KISTE_LANGUAGE="en", TZ=NOON)
def in_english(k):
    k.reply("One moment.", {"tool": "Read"}, "It is 14:30, Dr. Miller comes on January 9 at 9 am. That costs $5.")
    j = k.ask("What time is it?")
    assert j["status"] == "done" and "Dr. Miller comes" in " ".join(k.listen(j))
    late = k.ask("And tomorrow?", interrupted=j["id"], heard=1, recorded_at=int(time.time()) - 600)
    assert late["done"] and "Alex interrupted" in prompts(k)[-1] and "Alex recorded" in prompts(k)[-1]
    k.ask("Okay, new conversation.")
    k.ask("Why is the sky blue?", STRANGER)
    k.ask("And at night?", STRANGER)
    assert "Conversation so far:" in prompts(k)[-1]
    k.reply({"error": "You've hit your session limit · resets 3pm"})
    assert "quota" in k.ask("Hello?")["error"]

