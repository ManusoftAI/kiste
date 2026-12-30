# How the server works

For people who want to look inside. Installing and first steps: [README](../README.md). Using it: [using.md](using.md).

## The way of a question

Audio or text → speech recognition → who is speaking? → language model → speech output, sentence by sentence.

`api.py` → `voices.py` → `pipeline.py` → `speech.py`, put together in `server.py`. `app.py` is only the entry point.

- **Jobs** are on disk: `data/jobs/<id>/` with the recording, `job.json` and the answer. After a restart unfinished jobs go on.
  Nothing of the owner is deleted automatically.
- **The conversation** is in `data/state.json`. A new one starts after 30 minutes, with `new=1`, or when you say "New
  conversation". `voice-resume` opens the current one in the terminal. While it is open there, a voice message
  goes on in a copy, otherwise the two would split the history.
- **Answers in parts:** what the model writes is voiced right away, also "one moment, I am looking" before it uses a tool. The
  first part is the first sentence, later ones are longer. The next part is ready before the current one has been played.
- **Said while the model works:** it reaches the model at once, between two steps of its work, instead of waiting until the answer is finished. The answer before
  ends there, the rest belongs to what you said last. The server confirms it: "Got it, I pass it on". A step that takes long, such as a slow command, still
  has to end first. This needs a brain that can do it (`follow_ups` in its capabilities): Claude Code can; Codex and the OpenAI-compatible ones answer one question after the
  other. It only counts for the owner, at the same device and in the same conversation; a new conversation always waits. Under `[owner]` in `config/kiste.toml`,
  `follow_ups = false` switches it off and `follow_up_reply = false` only the confirmation.
- **Recordings sent late** have a worker of their own, in a copy of the conversation, so whoever asks something meanwhile neither waits nor gets both mixed
  up. The conversation goes on with whichever is finished first, and the other question and answer are told to it with the next message. This needs `forks` in the
  capabilities of the brain, or one that keeps no sessions.

The HTTP interface is described in [protocol.md](protocol.md).

`kiste setup` puts the server and Pocket TTS into the autostart, `kiste/service.py` writes the files for launchd or systemd.
On Windows an entry in the registry starts `kiste/windows.py` at login, which keeps both running without a window; their logs are in `data/logs`.
`kiste serve` runs both in the window, `kiste setup --no-autostart` leaves the rest to you.

## Speech recognition

`parakeet` (default, 2.4 GB) or `whisper`. On an i5-7500T a recording of a few seconds takes Parakeet 0.6 s, Whisper `small`
1.9 s and `large-v3-turbo` 9 s. Do not use the int8 version of Parakeet: with German recordings it returned nothing.
Recordings of up to 10 minutes are cut in pauses and recognised piece by piece; 8 minutes take about a minute.
`av` is pinned below 16 because faster-whisper 1.2.1 does not work with newer ones.

### Words it should know

Names and foreign words are often heard as something more common. Put them into `config/words.txt`, one per line, spelled the way you want to
read them:

```
Kiste
Claude
Home Assistant
```

The list counts from the next question on, without a restart, also for meetings. Lines with `#` are comments, words of fewer than 3 letters
are left out.

- **How it works:** Whisper gets the words as hints, unless `hints` is set under `[whisper]`. Parakeet takes no hints. For it the server searches the
  recording a second time and gives texts with a word of the list a bonus. Only the place where the word is changes, everything else stays as
  it was heard without the list.
- **How much it helps:** in German recordings with a box, "Kiste" was right in 42 instead of 14 of 60 short ones, with which the bonus was chosen, and in
  25 instead of 14 of 69 others. It was not said in all of them.
- **What it costs:** on an i5-7500T about 0.1 s for a recording of 2 s and 0.2 s for 7 s. For a meeting of two hours it can be ten minutes
  more, nobody has to wait for that.
- **Keep it short.** Each word is also heard more easily where nobody said it. A few dozen that you really use are better than hundreds. Common
  words that are heard right anyway do not belong in it.

If a word is still wrong, try the way it is spoken in a line of its own, or a longer form ("Home Assistant" instead of "Home").

## Dictation

`kiste/dictation.py`, for programs that insert what you say where the cursor stands, such as the app for the computer. It is no question: no answer,
no job, no recording is kept, and the conversation does not know of it. The texts can be read again for 7 days in `data/dictations`, `keep_days` under
`[dictation]` changes that, `0` keeps none.

- **Or as a question:** one that begins with "Dictate …" is a dictation as well, if the program that asks can insert text, and on the box. The job
  stays, but without the recording and the words.
- **From the box into the computer:** `kiste/cursors.py`. If [the app](../client/README.md#dictations) is allowed to, it waits at the server for what is dictated to the box and
  puts it where the cursor is. Only if the voice check recognises you; without a voice check everybody counts as you. Of several computers the one used last gets the text, unless one was chosen on the box (kept in `data/cursors.json`, for 30 minutes after the last dictation) or named: "Dictate to Windows: …". In any case it is with the dictations.
- **Corrected by the brain:** words that were heard wrong, punctuation, "um", and what you take back yourself ("on Tuesday, no, Wednesday"). It gets the words
  of `config/words.txt`, but no tools, and is told to write down questions and instructions instead of following them.
- **Or it changes what stands there:** the computer says what is marked there and what was dictated last, and the same request decides between a new text, a change, deleting and undoing. See
  [Changing what stands there](../client/README.md#changing-what-stands-there). In doubt it is new text. `change = false` switches that off, for example for a small model that confuses the two.
- **What is special about a program,** such as a terminal or an e-mail, is in a text file each: [targets](targets.md).
- **It has little time:** 3 seconds, 3 more if it is about a text that stands there, longer texts a little more. If it takes longer, fails or returns something quite different, you get the text as it was
  heard. Claude Code is started while the speech recognition is still at work, which hides most of its start.
- **Which brains can do it:** Claude Code and the OpenAI-compatible ones. With Codex the text stays as it was heard, since it cannot be asked without its tools.
- **Another model only for this:** `brain`, `model` and `url` under `[dictation]`. A small one on the computer of the server is enough, and then neither the sound nor the
  text of a dictation leaves your computers. The address is seen from the server, not from the program you dictate with. For LM Studio:

  ```toml
  [dictation]
  brain = "openai-compatible"
  url = "http://127.0.0.1:1234/v1"
  model = "the name LM Studio shows"
  ```

  With only `model`, the brain that answers corrects as well, but with that model. Thinking is switched off for it (`reasoning_effort` `none`), otherwise a local model takes
  longer than anybody waits. If it cannot be reached, the text stays as it was heard; it never goes to another model instead.
- `correct = false` under `[dictation]` switches the correction off.
- **What the correction uses:** with Claude Code about 1,200 tokens in and 40 out for a sentence of 15 words. If there is a text before it or something is marked, about 1,600 in, and the changed text comes out as a whole. Nearly all of
  what goes in are the instructions, so one long dictation is cheaper than many short ones, and every name in `config/words.txt` adds a few tokens. It gets no tools, no files and no
  conversation, which is why it is far less than a question. Hearing the words happens on your own computer and uses none; without the correction a dictation uses none at all.
  Measured in December 2026 with Claude Code 2.1.358 and Opus 5.6 at low effort, which put such a sentence at $0.006. Another model counts differently.

## Meetings

What the box has recorded arrives in `data/meetings/<id>/`. As soon as it is complete and nobody waits for an answer, the
server writes `transcript.md` (and `transcript.json`) next to it: who said what, with the time. Nothing leaves the computer.
Your voice is recognised if the server has learned it, the others are "Speaker 2" and so on, and their voiceprints are not
kept. After 7 days the recording is deleted, the transcript stays; if a piece could not be read, everything stays. Two hours take about 20 to 40 minutes on an i5-7500T. People who talk at the same time end up as fragments.

After that the language model gets the transcript and writes `minutes.md` with a title, a summary, decisions and tasks. It has no tools
for this: what somebody says in a meeting must never get anything done. Claude Code and models that can only talk do this. Codex
cannot be run without its tools, so with it there are no minutes by themselves, ask for them.

How to record and what to say: [using the Kiste](using.md#meetings). On the box a meeting can be talked about: `about=meetings:<id>`, see [protocol.md](protocol.md). It is a conversation of its own, only
with the owner. A model with tools can put the minutes where you keep your notes or send them, as far as it can reach that.
Say "name the speakers", and it plays a few seconds of each voice and asks who that is, as long as the recording is there.
Names, title and deleting go through `python -m kiste.apps.meetings`, you can use it as well. Deleted is the folder of the meeting,
not what Claude Code or Codex keep of your conversation about it.

All of this is one app, `kiste/apps/meetings/`. Without this folder the rest of the server works as before.

## Speech output

`pocket` (Kyutai Pocket TTS, a program of its own on `127.0.0.1:10042`) or `piper`. Pocket sounds more natural, Piper needs less
computing power and steps in when Pocket fails. On a processor with 4 cores set `RAYON_NUM_THREADS=2` for Pocket: with all
four it took almost three times as long. The smaller model `german` is faster but repeated words in a test.

Before speaking, words are rewritten with `kiste/lang/<code>/pronunciation.txt` and your `config/pronunciation.txt`, which wins.
Entries in capitals only match capitals. The files are read again when they change.

## Your own instructions

What the agent should always know or do goes into a text file, in your own words, for example `config/owner.md`:

```
- keep answers to two sentences unless I ask for more
- "the shop" is my bicycle shop, its files are in ~/shop
- never search the big disks
```

Then `instructions = "owner.md"` under `[owner]` in `config/kiste.toml`, and `kiste restart`. Or say it to the Kiste: with Claude Code or Codex it writes the
file itself. It is added to the built-in instructions, stays on your computer apart from the model you use, and survives updates. For the kids mode there is
`instructions` under `[kids]`.

## Whose voice?

At first everybody who can press the key is answered. To let the box obey only you, say:

> "Learn my voice"

It reads out five sentences, you repeat each as a new recording, and the check is on from then on. No restart, no file to edit. "Cancel" stops it. This
happens on your computer without the language model; the first time it loads 25 MB.

- **Every device adds a voiceprint of its own,** nothing is lost: the box keeps its one when the iPhone learns, and the one that fits best counts.
  Learning again on the same device replaces only the voiceprint of that device.
- **The iPhone has another microphone.** Say it there as well. If the iPhone is refused already, start with the shortcut Kiste Text, then speak the sentences
  with the shortcut Kiste.
- **You are not recognised any more,** because of a cold or a new microphone? Say it again as soon as you are recognised. If that does not happen, set
  `check = "off"` under `[speaker]` in `config/kiste.toml`, restart, say it, remove the line, restart.
- **Everybody again:** `check = "off"`, restart. To forget your voice, delete `data/speaker-profile.json` as well.
- **The first one wins.** As long as no voice is known, whoever says it first becomes the owner. So do it early.

To look closer: `check = "log"` refuses nobody, but the log (`kiste logs`) has a line `speaker score=…` for every recording. `min`, 0.4 by default, belongs
between your values and those of others. If you are turned away now and then, try `min = 0.35`: in our measurement it recognised 243 instead of 236 of 245
recordings, and still none of 15 of other voices. `uv run python speaker.py enroll` learns from the recordings the server has kept, at least three for every
device, most of them yours, and replaces the profile.

Very short answers such as "yes" cannot be recognised. They pass if you have just been talking, but the model is told that
the voice is unchecked and must not delete or send anything because of them. Typed text is not checked.

## Kids mode

The app for the computer has a button of its own for it: there everybody is answered like a child, whoever speaks, and even while the kids mode is off for other voices.

Say "Kids mode on" or "Kids mode off", it counts at once and only from the owner. Or set `[kids] enabled`; whatever was changed last wins. Then
other voices get a learning helper instead of a refusal. Claude then runs in a new container for
every question, without files of the server, without memories, MCP servers or a shell; its only tool is web search.

This needs Linux and Docker, with the image loaded once: `docker pull debian:trixie-slim`. Run `claude setup-token`, put the token into `.env` as `KISTE_CLAUDE_CONTAINER_TOKEN=…` and restart. Without a token the mode stays off. It also needs the
[voice check](#whose-voice), otherwise everybody is the owner.
`openai-compatible` works as well (`kids.brain`), also on a Mac. There is a limit of questions per day. Questions and answers are kept as text
in `data/kids/` for 30 days, the recording is deleted after recognition. After another voice has spoken, the box holds back the
owner's waiting answers until the owner speaks again.

## Settings of the box

Some values of the box can be changed without new firmware, under `[box]` in `config/kiste.toml`. For example, to let it fall asleep after 30 seconds:

```toml
[box]
sleep_after = 30
```

Then `kiste restart`. The box asks its first server for them at every start and every 15 minutes, and remembers them, so they also count
where it does not reach the server. What you take out has its default again. A value that does not fit is refused at the restart.
[config.example/kiste.toml](../config.example/kiste.toml) explains all of them: dimming, going dark and falling asleep, the battery warning,
quiet hours for the gong of a meeting, how long missed answers are read out, when the box looks for a better access point, and how strongly it transmits.

The shorter `sleep_after`, the longer the battery lasts, but the more often a question starts with waking up, which takes the box some seconds longer
to answer.

## iOS Shortcuts

`kiste phone`, or `kiste connect` and then the iPhone, shows a code in the terminal. Scan it with the camera of the iPhone: a page of your own server opens, copies the connection (address and
token), and offers both shortcuts, one records, one dictates. Each asks for the connection when it is added, paste it there. The page goes through it tap by tap, in English or
German, and says how to start them faster. Then the command waits for
the first question from the phone and says whether it worked. The code holds your token, so only show it to people who may ask your server.

iOS only takes signed shortcuts. Signed ones for everybody are in `shortcut/ready`, with no address and no token in them, so this works on Linux as well.

The iPhone has to reach the server: at home in the same Wi-Fi, elsewhere through a tunnel such as WireGuard. The dictation uses the language of the phone.

To change them: `python3 shortcut/build_shortcut.py --ask shortcut/ready`, which needs [Cherri](https://github.com/electrikmilk/cherri). Then run `kiste phone` on a Mac:
it sees that the signed ones are older and signs new ones, through Apple. Copy them with their `.sha256` from `data/phone` to `shortcut/ready`. The certificates
of Apple in them end in January 2028; if iPhones refuse them then, sign them again in the same way. Without `--ask`,
your address and token are built in (`KISTE_URL=http://<server>:10041`, token from `.env`): do not pass those on and never use Cherri's `--hubsign` for them.

## Tests

- `tests/run.sh`: everything below except the last two. No network, no real data.
- `tests/server`: single parts. `tests/flow`: whole conversations over HTTP, compared with recorded ones.
- `tests/box`: the logic of the firmware, compiled for the PC, with a simulated clock, card, network and server. One story with its
  log: `tests/box/run.sh <name>`.
- `tests/page`: clicks through the setup page in a real browser (Docker, otherwise skipped).
- `tests/view/view.sh`: draws screens of the box on the PC, in English and German. Needs the ESP-IDF image.
- `tests/view/film.sh`: renders the film in the README from these screens, with `KISTE_LANG=de` in German (texts in `tests/view/lang`). The music comes from
  `music.py`, `KISTE_MUSIC=0` leaves it out.
  With `--stills`: a picture of every design, see [designs.md](designs.md). `tests/view/designs.py` makes the one in the README from it. `film.py --banner` draws the banner.
- `tests/run.sh --live`: also asks the running server. Costs one question.

Only the device itself shows whether display, touch, sound, sleep, real Wi-Fi and updates work.

## Firmware

`kiste box` takes the firmware you have built, otherwise the published one, which `install/release.sh` makes: without your settings, and
searched for them afterwards. `box/build.sh` runs the tests, builds, and puts the update into `box/dist`, where the box finds it. `box/build.sh push` tells the box
to look now. `box/branch.sh` does the same from a Git worktree. First settings can be built in, for a box you
cannot reach otherwise. They are in `.env`, for `box/branch.sh` also in `config/box.env`, and the box only takes them while it has none of its own: `BOX_SERVER_URL` and `BOX_SERVER_NAME`,
`BOX_HOME_SSID` (which of its networks is home), `BOX_HOTSPOT_MATCH` and `BOX_HOTSPOT_PASS` (hotspot of your phone, its whole name), `BOX_LANG`, and WireGuard
from `box/wireguard-box.conf`. Never pass on such a firmware.

A version that does not start is replaced by the one before, and the box waits for a newer one. `POST /ota` tries it again anyway.
A new app: [extend.md](extend.md#an-app-for-the-box). Nothing in `voice_engine.c` may block the button; the stories `second_question_*` check that the box listens again within 0.4 s.
