# The protocol between device and server

For your own device, app or script. The box is only one client: everything is HTTP and JSON, and `curl` is enough.

```
curl -H "Authorization: Bearer $TOKEN" -F audio=@question.wav "http://server:10041/api/ask?wait=50"
```

All calls except `GET /health` and the page `/phone` with its shortcuts need the token, as the header above or as `?token=…` for clients that cannot set headers (it then
appears in the log of the server). Errors are `{"error": "…"}` with a fitting status: 400 bad request, 401 wrong token,
404 unknown, 413 larger than 50 MB. There is no TLS: use it at home or through a tunnel such as WireGuard.

## Ask

**`POST /api/ask?wait=<seconds>`**, a form with

| Field | |
|---|---|
| `audio` or `text` | the question. Audio in any format ffmpeg reads, up to 10 minutes |
| `id` | a UUID you choose. Send the same one again after a broken connection: it stays one question. For a long recording, ask first whether it arrived: `GET /api/jobs/<id>`, 404 = send it again |
| `new=1` | start a new conversation |
| `source` | what is asking, e.g. `kitchen`. The voice check learns one voiceprint per source. `box` shortens some answers, see below |
| `device` | a name for this very device, if several share the server. See `GET /api/jobs` |
| `can` | which commands the device knows, today `4`, see `do` below |
| `does` | not for the box: what your device can do of these, with spaces between, such as `open.meetings volume.up server` |
| `servers` | together with `can`, if there are several: what it can change to by voice, `[{"id": 1, "name": "Home", "place": "home", "on": true}, …]`. `place` is `home`, `work`, `cloud` or empty, `on` the one in use. No addresses |
| `inserts=1` | your program can put text where the cursor stands. A box with `can` from `4` on does not need it: there the text goes to a waiting computer, see `/api/cursor` below, and the answer says where it is. If the recording begins with "Dictate …", it then becomes text instead of a question, see `dictated` below. "Dictate to Windows …" goes to that computer; if it is not `device`, the server passes it on, and the answer says whether it was inserted. With `literal` it is not corrected |
| `to` | together with `inserts`: the computer a dictation goes to if none is said, one of `names` in `/api/box/cursor` |
| `recorded_at` | Unix time of the recording, if it was made earlier. Several of a device that arrive more than two minutes late, one right after the other, get one answer together, see `answered_in` |
| `about` | `app:key`, a conversation of its own about something: `meetings:<id>` for a recorded meeting. It has its own memory, and only the owner is answered |
| `interrupted`, `heard` | the user talked into an answer: id of that job, and how many of its parts were heard completely. The model is told what was missed |

**`POST /api/say?wait=<seconds>`** takes the audio (with its `Content-Type`) or `{"text": "…", "new": "1"}` as the body, and `id`,
`new` and `source` in the query.

Both return the job as soon as it is finished or `wait` is over (at most 55 s, default 25). `wait=0` returns when the upload is
stored and the voice is checked.

**`POST /api/dictate`** turns speech into text for another program and asks nobody. The body is the audio with its `Content-Type`, the
answer `{"text": "…", "heard": "…", "corrected": true, "enter": false}`: `text` is what to insert, `heard` what the speech recognition understood, `corrected` false if both
are the same because there was no correction. `text` is empty if nobody spoke. `enter` is true if "Enter" was the last word: it is not in `text`, press the
key after the text, but only if that was really inserted. With `literal=1` nothing is corrected. The call returns when the text is ready. The recording
is not stored, the text for some days. After a broken connection just send it again, with the same UUID as `id` it stays one. `device` is a name for this device. Older servers answer 404. See [dictation](server.md#dictation).

With `insert=1` the device has no cursor of its own, like the box, and the text goes to a computer that waits for it. `inserted` in the answer is the name of that computer,
or empty: there was none, or another voice was speaking. `to=<computer>` is only that one, one of `names` below: for a device with a cursor of its own whose user has chosen another computer. Leave `insert` out for what was recorded long ago.

**`GET /api/box/cursor?device=<name>`** answers `{"name": "Mac", "names": ["Mac", "Windows"], "chosen": false, "there": true}`: that computer would get the text now. Empty if there is none. For the display, before somebody speaks.
`names` are all that wait. Older servers send only `name`.

**`POST /api/box/cursor?device=<name>&to=<computer>`** chooses one of `names` for this device, with an empty `to` the one used last again; the answer is the same. It then gets every text of this
device, also from `/insert` and "Dictate …", no matter when it was used. If it is not `there`, nobody gets the text. 30 minutes after the last dictation the choice is forgotten.

**`GET /api/cursor?device=<name>&idle=<seconds>&wait=<seconds>`** is that computer: it waits up to `wait` seconds (at most 55) for such a text and answers `{"id": "…"}`, empty if there was none, then
it asks again. `idle` says how long nobody has touched it: the one used last gets the text, and none that was not used for 30 minutes. **`POST /api/cursor/{key}`** fetches the text, `{"text": "…", "enter": false}`,
within 3 seconds and only once, otherwise 410: a computer that was asleep must not write it later. **`POST /api/cursor/{key}/done?ok=<0 or 1>`** says whether it is written.

With `looks=1` in `GET /api/cursor` the computer can also say what stands there. The answer then may be `{"id": "…", "look": true}`: not a text, but the question what is marked. It
answers within 1.5 seconds with **`POST /api/cursor/{key}/place`** and a place as below, and calls again: the text comes with the next call. `change` in it says what to do:
nothing or missing: insert `text`. `change`: `text` takes the place of what is marked, or of the text dictated last. `delete`: that goes. `undo`: the last text, change or deletion is taken back.
If it does not stand there any more, nothing may be touched: `ok=0`.

**`POST /api/place`** is the same for a device with a cursor of its own, before `/api/dictate`: a JSON object of what stands there, the answer is `{"id": "…"}` for `place` in the
address of `/api/dictate`. Whose answer then has `change`, too, and also `failed`: something is marked, but there is no new version of it, so leave it alone.
All fields may be missing: `marked`, `before` (the text dictated last, if the user is still in the same program), `undo` (`true`: something can be taken back), `target` and `system` (`mac`,
`windows`): which program it is. It is kept for five minutes, in memory only. Older servers answer 404.

**`GET /api/targets?os=<mac or windows>`** returns `{"targets": [{"id": "nano", "programs": ["com.apple.Terminal"], "title": ["nano"], "behavior": {…}}]}`: the programs that need something special, see
[targets.md](targets.md). The first one that fits counts; the last one has no `id` and fits always.

**`GET /api/dictations?limit=<n>&chars=<n>`** returns what was dictated in the last days, by all devices, newest first:
`{"days": 7, "dictations": [{"id": "…", "t": <Unix time>, "text": "…", "device": "mac"}]}`. `chars` cuts long texts.
**`GET /api/dictations/{key}`** is one of them, whole. **`DELETE /api/dictations/{key}`** deletes one.
**`POST /api/dictations/{key}/insert?device=<name>&to=<computer>`** writes it once more where the cursor stands, on the computer that would get a new one, see `/api/cursor`, or only on `to`: `{"inserted": "mac"}`, empty if
none took it. Every call writes it again, so do not repeat one that got no answer.

## Older conversations

**`GET /api/conversations?limit=<n>`** lists what the owner has talked about, newest first:
`{"conversations": [{"id": "…", "t": <Unix time of the last question>, "n": 3, "title": "the first question", "summary": "what it was about", "on": true}]}`. `summary` is empty
until the conversation has been quiet for some minutes, then show `title`. `on` is the one the next question
belongs to. Not in there: the kids mode, and conversations about a meeting. Older servers answer 404.
**`GET /api/conversations/{key}`** is one of them: `{"id": "…", "t": …, "turns": [{"t": …, "question": "…", "answer": "…", "job": "…"}]}`, oldest first.
`job`: this answer can be heard again, word for word and without asking the model: fetch the parts of [this job](#hear-the-answer-while-it-is-being-made) from `after=0`. Ignore `do` in it, and do not
send it as `interrupted` if it is cut short. Empty or missing: its sound is not there.
`?last=<n>&chars=<n>` leaves only the last turns and cuts long texts, for a small display.
**`POST /api/conversations/{key}/continue`**: the next question belongs to this one, from whatever device.

## The kids mode, whoever speaks

**`POST /api/kids/ask`** takes the same as `/api/ask`, but always answers in the [kids mode](server.md#kids-mode), without looking at the voice, also if the owner has not switched it on for
other voices. `about`, `inserts` and `can` do not count there. For a screen of their own, and to try it out. The path is another one on purpose: an older server answers 404 instead of
treating the question like one of the owner. 409: no model is set up for the kids mode.
**`GET /api/kids/conversations?limit=<n>`**, **`GET /api/kids/conversations/{key}`** and **`POST /api/kids/conversations/{key}/continue`** are as above, for what was asked in the kids mode.

## The job

```json
{"id": "…", "status": "thinking", "done": false, "ready": "no", "who": "owner", "source": "kitchen",
 "created": "2026-01-31T18:00:00+00:00", "updated": "…", "session_id": null,
 "transcript": "What time is it?", "answer": null, "error": null, "parts": 1,
 "speaker": {"score": 0.71, "seconds": 2.4, "ok": true}, "timings": {"speaker": 0.1, "stt": 0.4}}
```

- `status`: `queued` → `transcribing` → `thinking` → `speaking` → `done` or `error`. An error has a sentence for the user in `error`
  and is voiced as well.
- `ready` is `done` as "yes" or "no", for clients that have trouble with booleans. When it is done there is `audio_url`.
- `readable`: true when the whole `answer` is known and the first parts can be played, while the rest of it is still being voiced. That is up to two minutes before `done` with a
  long answer, and the moment to tell somebody who is not waiting in front of the device. Older servers do not send it: then take `done`.
- `session_id`: the conversation of the language model this belongs to, once it has answered.
- `answered_in`: only there if the answer is in another job, the one with this id: several were answered together, or the user added something before
  anything was said. This one is `done` with an empty `answer` and no parts, there is nothing to play.
- If the user says something while the model still works, a job may end early: `done`, with what was said so far. The answer goes on in the job of what was said last. So
  play the jobs in their order, each until `more` is "no".
- `timings`: seconds each step took, `speaker`: how well the voice fits. Both are for looking at, they can change.
- `who`: `owner`, `short` (too short to check, in the middle of the owner's conversation), `kids`, `reject`, `unclear`. **If you
  store answers for later, only play those of `owner` and `short` after somebody else has spoken.** Without a voice check
  everybody is `owner`.

`GET /api/jobs/<id>?wait=…` returns it again and waits until it is finished.

## Hear the answer while it is being made

`GET /api/jobs/<id>/next?after=<n>&wait=25` waits for the part after number n. Start with 0.

```
after = 0
repeat:
    r = GET /api/jobs/<id>/next?after={after}&wait=25
    if r.ready == "yes":  play r.url (with the token); after = r.part
    until r.more == "no"
```

`text` is what is said in this part. With `more` = "yes" and `ready` = "no" the time was simply over: ask again. Fetch the next part
while one is playing, then there are no gaps. Errors come as one part, so this loop is all you need. `empty` = "yes" is only there if nothing was said in
the recording (`text` says so): the box then goes on with the answer that was interrupted by it, after the last part that was heard.
`dictated` is only there if you have sent `inserts`: the text to insert, and `enter` as with `/api/dictate`. It comes at the end, without any part. The recording is already deleted, and the job forgets the words (`transcript` is empty): they are only in
`/api/dictations`, under the id of the job.

`do` in the last message is something the device itself does after reading out: `meeting.start`, `open.meetings`, `open.settings`,
`open.setup`, `open.home`, `volume.up`, `volume.down`, `brightness.up`, `brightness.down`. It comes from a sentence the server knows, or from the agent with `kiste do`. With `can` `2` there may be several, up to five with a space between them, to be done in this order, with `3` also `server.<id>`: change to that one of its `servers`, with `4` also `open.dictations`. It is only there for a minute, never for
recordings that had to wait, and only for a client that has sent `can`, with `source` `box` or with `does`. Ignore what you do not know.

The sound itself is at `GET /api/jobs/<id>/parts/<n>`, the whole answer at `GET /api/jobs/<id>/audio` once it is done. It is m4a, or
with `?format=wav` or `?format=mp3` that format.

With `source=box`, `answer` is always empty here and `transcript` has at most 500 characters: small devices read `text`.

## Everything else

| Call | |
|---|---|
| `GET /api/jobs?since=<ISO time>&limit=20&brief=1&device=<name>` | jobs changed since then, newest last, at most 200. Any time zone; without one it is UTC. `brief` leaves texts and details out, `device` what other devices have asked. `answered_in` names the job that has the answer, if this one was answered together with others. To catch up on answers after a break |
| `POST /api/conversation/new` | the next question starts a new conversation |
| `GET /api/box/usage` | quotas of the language model, shape: `usage_shape()` in [`contracts.py`](../kiste/contracts.py) |
| `GET /health` | `{"ok": true, "queue": 0}` |
| `GET /api/version` | `{"version": "0.3.0 (1a2b3c4, 2026-12-31)"}`, for people to read: the commit is only there if the server came from Git. Older servers answer 404 |
| `GET /phone` | the page that `kiste phone` opens on an iPhone. The token stands behind the `#`, so the server never sees it |
| `GET /phone/{name}.shortcut` | a signed iOS shortcut for that page, `Kiste` or `Kiste Text`, 404 if there is none |

For a device that updates itself like the box:

| Call | |
|---|---|
| `GET /api/box/firmware?version=…&ip=…&reset=…` | `{"version", "size", "sha256"}` of the newest firmware, no `version` if there is none. In both cases `tz`, the time zone of the server for the clock of the box, as in `CET-1CEST,M3.5.0,M10.5.0/3`. With `config=1` also `config`, what is set under `[box]` in `config/kiste.toml`, as in `{"sleep_after": 30}`: whole numbers, and what is missing has its default |
| `GET /api/box/firmware.bin` | the file |
| `POST /api/box/arrived?device=…` | after sending several recordings that had been waiting: `recordings`, how many of them are being worked on. From two on also `seconds`, roughly how long the answer will take, so stay awake for it, `text`, what to tell the user, and `job`, with which you play it [like an answer](#hear-the-answer-while-it-is-being-made). Older servers answer 404 |
| `POST /api/box/status?bat=…&mv=…&charging=…&rssi=…` | battery and signal, once a minute |
| `POST /api/box/log?boot=…&pos=…` | new log lines as the body, at most 64 KB. The same `boot` and `pos` again is no duplicate |
| `GET /api/box/meetings?device=…` | `{"meetings": [{"id", "t", "s", "state", "days", "title", "done"}]}`, newest first, at most 40, those of other devices left out. `t` start (Unix time, 0 = unknown), `s` seconds, `state` `arriving`, `waiting`, `writing`, `failed`, `silent`, `names` (it is open who spoke), `ready` or `gone` (deleted: with `device` they stand at the end, delete your copy and do not show it), `title` empty until there are minutes, `days` until the recording is deleted (-1 = it is gone), `done` true: written down as a whole, with title and minutes if there will be any. Your copy is no longer needed, and this is the moment to tell the user |
| `POST /api/box/meetings/{meeting}/{name}?device=…` | one file of a recorded meeting as the body, at most 10 MB: first `meta.json`, then `000.opus`, `001.opus` … with five minutes each, at the end `end.json`. The server looks at the content, not at the name: a piece may also be a WAV of 16 kHz, 16 bit and one channel, five minutes of it just fit. The same file again replaces it |

## Calls to the box

Port 80. The address is in `data/box.json` on the server. The token is that of the first server.

| Call | |
|---|---|
| `GET /info` | version, address, memory, state of update and WireGuard. Without a token |
| `GET /log`, `GET /lastlog` | the log since the start; that of the run before, with a report after a crash |
| `POST /ota` | look for an update now |
| `POST /reboot` | |
| `GET /setup` | the setup page, only while the box shows its QR code |

## Rules for changes

Boxes and servers are not updated at the same moment. New fields are fine, clients ignore what they do not know. Do not rename or
remove anything, and give new parameters a default.
