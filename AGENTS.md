# For coding agents (and people in a hurry)

A voice box (ESP32-S3, C/C++, `box/`) and its server (Python, `kiste/`). The server turns speech into text, asks a language model or agent and
speaks the answer. Read this file first, it says where everything is.

- [You are the agent inside the Kiste](#you-are-the-agent-inside-the-kiste): somebody asks you by voice to change the thing you speak through
- [How it works](#how-it-works), [Where to change what](#where-to-change-what), [Commands](#commands), [Rules](#rules), [Traps](#traps)

## You are the agent inside the Kiste

You run on the computer of the server, in the working folder of the user. This folder is the Kiste itself, and you may change it if you are asked to.

**First look for the smallest place.** Most wishes need no code:

| The wish | Belongs in | Counts from |
|---|---|---|
| a word is pronounced wrongly | `config/pronunciation.txt` | the next answer |
| a word or name is heard wrongly, again and again | `config/words.txt`, one per line, the right spelling, not what was heard (copy the head from `config.example/words.txt`). Only words that are really missing, see [docs/server.md](docs/server.md#words-it-should-know) | the next question |
| how you should answer, what you should always know | `config/owner.md` (create it if it is missing), set as `instructions` under `[owner]`, see [docs/server.md](docs/server.md#your-own-instructions) | restart |
| another voice, model, pause before a new conversation, a daily limit, whether you hear what is said while you work and whether that is confirmed | `config/kiste.toml`; every setting is explained in `config.example/kiste.toml` | restart |
| notes, a memory, "a second brain" | [docs/second-brain.md](docs/second-brain.md), second part | see there |
| a model, voice or speech recognition that is not built in, another language | a file in `extensions/`, recipes in [docs/extend.md](docs/extend.md) | restart |
| dictating into a program that needs something special: other keys, another style, "make it work in nano" | a target, one text file in `extensions/targets/`: [docs/targets.md](docs/targets.md), try it with `kiste.check target NAME` | the next dictation |
| other colours and shapes on the display | a design, one JSON file on the memory card: [docs/designs.md](docs/designs.md) | restart of the box |
| when the box dims, goes dark or falls asleep, battery warning, quiet hours, changing between access points, transmit power | `[box]` in `config/kiste.toml` | restart, then the next start of the box or 15 minutes |
| Wi-Fi, servers, WireGuard, language of the box | not you: Settings → Setup on the box, see [docs/using.md](docs/using.md#setup-page) | at once |
| anything else the server does | code in `kiste/` | restart |
| anything else the box does, a new app for it | code in `box/firmware/`, see [its guide](box/firmware/README.md) | build and update |

`config/`, `extensions/` and `.env` are not in Git and survive every update. Never read `.env` aloud, and do not print it: it holds the token.

**Changing code:**

1. Say in one sentence what you are going to do. `git status`: changes that are not yours stay as they are.
2. Work on a branch of your own, `git switch own 2>/dev/null || git switch -c own`, and commit every finished change. Updates then come with
   `git fetch && git rebase origin/main`.
3. Write the test first, then change the code. Then run the tests, see [Commands](#commands).
4. **Server: `uv run python -m kiste restart`.** It tries out the new version and says what is wrong with it; if it is fine, the server
   restarts by itself 20 seconds after your answer. Never use `systemctl`, `launchctl` or `kill` for this: you would cut off your own answer. Only
   changes in `.env` need a real restart, which the user has to do.
5. **Box:** building takes minutes, longer than anybody listens. Start it detached and say that the box updates itself in a while:
   `setsid nohup box/build.sh push > data/build.log 2>&1 &` (on a Mac without `setsid`). It runs all tests first. The box takes the update when
   nobody is using it, and goes back to the version before if the new one does not start.
6. Say in one sentence what is different now and how to try it. No file names.

**Too big for a voice answer?** After ten minutes an answer is cut off, and nobody wants to wait four. Say so, do a first useful step, or offer to go on at the
computer: `./voice-resume` in this folder opens this very conversation in the terminal, if the agent can do that.

**Something is broken?** `uv run python -m kiste doctor` first. `data/jobs/` has every question with its times, `data/box-log/` the log of the box, `curl http://<ip>/info` (address in
`data/box.json`) its state. The log of the server: `journalctl --user -u kiste-server`, on a Mac `~/Library/Logs/Kiste/`, on Windows `data/logs/`. Find the cause before you change anything.

## How it works

```
box or phone ──recording──▶ api.py ─▶ voices.py ─▶ pipeline.py ─▶ speech.py ──parts of the answer──▶ box or phone
                             │          who speaks?   │     ▲          text → WAV, sentence by sentence
                             ▼                        ▼     │ Say, Working, Done
                      data/jobs/<id>/            stt adapter, brain adapter
```

- **A question is a job**: a folder with the recording, `job.json` and the parts of the answer. One worker thread takes them one after the other, a second one
  those that were sent late. Only what the owner says while the brain is still at work goes straight to it, and the rest of the answer then belongs
  to that job: `_pass_on` in `pipeline.py`.
  The box sends a job under an ID it made up, so it can repeat an upload, and then asks for part 1, 2, 3 …
- **A brain is a generator.** It yields `Say(text)` whenever there is something to speak, and `Done` at the end. The first sentence is spoken while the
  model still thinks. If the generator is closed, the program behind it has to die, `agent_process.py` does that.
- **Everything exchangeable is an adapter** with a contract in `contracts.py`: brain, ears (`stt`), voice (`tts`), language. `registry.py` finds them by name, first in
  `extensions/`, then in `kiste/adapters`. `server.py` is the only file that knows all parts.
- **Apps** (`kiste/apps/<name>/`, on the box a component of its own) can be left out. They use the server only through `Host`, the server knows none by name.
- **Two profiles:** the owner, and the kids mode for other voices, with a model that is locked in.
- **The box** knows servers, networks and designs, but nothing about models or vendors. Its heart is `voice_engine.c`, a state machine in a task of its own.

## Where to change what

| | Where | Test |
|---|---|---|
| what the server says itself, the instructions for the model | `kiste/lang/<code>/__init__.py`, every language | `tests/server/test_settings.py`, `tests/flow` |
| how text is made speakable: numbers, times, Markdown | `kiste/speech.py`, `kiste/lang/<code>` | `tests/server/test_speech_text.py` |
| when a new conversation starts, what is remembered, older ones | `kiste/conversation.py` | `tests/server/test_conversation.py` |
| what is understood without the brain: learn my voice, new conversation, kids mode on | `kiste/commands.py`, `COMMANDS` in `kiste/lang/<code>` | `tests/server/test_commands.py` |
| "Learn my voice", the five sentences | `kiste/lesson.py`, `kiste/lang/<code>` | `tests/server/test_lesson.py` |
| who is answered, voice check, kids mode | `kiste/voices.py`, `speaker.py`, `kiste/profiles.py` | `tests/server/test_voices.py`, `tests/server/test_speaker.py` |
| the way of a question, errors, order | `kiste/pipeline.py`, `kiste/jobs.py` | `tests/server/test_robust.py`, `tests/flow` |
| something said while the brain works | `_pass_on` in `kiste/pipeline.py`, `FollowUps` in `kiste/contracts.py`, `follow_up_note` in `kiste/lang/<code>` | `tests/server/test_follow_ups.py`, `tests/flow` |
| recordings the box sends late, one answer for all, on a worker of their own (`late_queue`), and what the conversation remembers of both | `process_late` in `kiste/pipeline.py`, `SessionMemory`; that they have arrived and how long it takes: `kiste/arrivals.py`, `tell_arrived` in `voice_engine.c` | `tests/server/test_late.py`, `test_late_aside.py`, `tests/box/test_engine.c` |
| a call of the HTTP interface | `kiste/api.py` and `docs/protocol.md` | `tests/server/test_api.py` |
| dictation: speech becomes text in another program, corrected by the brain | `kiste/dictation.py`, "Dictate …" instead of a question: `_dictated` in `kiste/pipeline.py`, `DICTATE` in `kiste/lang/<code>`, `quick` in the adapter of the brain; inserting: `client/desktop/src/paste.rs` | `tests/server/test_dictation.py`, `client/core/tests/stories.rs` |
| what is special about dictating into a program: targets | `kiste/targets/`, one file each, the guide: `docs/targets.md`; what a file can say: `BEHAVIOR` there and `Behavior` in `client/core/src/target.rs` | `tests/server/test_targets.py`, `client/core/tests/targets.rs` |
| changing what is marked or was dictated last | the decision: `AFTER_A_TEXT`, `MARKED` and `Task` in `kiste/dictation.py`; what stands there: `Place`, `look` in `kiste/cursors.py`; on the computer: `client/core/src/scribe.rs`, `hands.rs`, `paste.rs` and `paste_windows.rs` | `tests/server/test_dictation.py`, `test_cursors.py`, `client/core/tests/targets.rs` |
| recorded meetings: transcript, minutes, talking about them | `kiste/apps/meetings/`, on the box `MeetingApp` | `tests/server/test_meetings.py`, `test_transcript.py`, `test_minutes.py`, `test_samples.py`, `tests/box/test_meeting.c` |
| Claude Code, Codex, other models: asking, but also finding, installing, logging in, checking (`SETUP`, `BrainSetup` in `contracts.py`) | `kiste/adapters/brain/`, for all programs `kiste/agent_setup.py` | `tests/server/test_brains.py`, `test_install.py` |
| speech recognition, voices | `kiste/adapters/stt/`, `kiste/adapters/tts/` | `tests/server/test_audio.py`, `tests/server/test_parakeet.py` |
| words the recognition should know, how strongly they count | `kiste/words.py`; measure a change with real recordings from `data/jobs/`, also with some where the word was not said | `tests/server/test_words.py` |
| the quota tile | `usage()` of the brain | `tests/server/test_usage.py` |
| installing, autostart, `kiste doctor`, a box over USB, erasing and restoring it | `install.sh`, `kiste/setup.py`, `kiste/service.py`, `kiste/usb.py`, the look and the questions: `kiste/terminal.py` | `tests/server/test_install.py`, `tests/server/test_usb.py`, `tests/server/test_terminal.py` |
| everything that is different on Windows: installer, autostart, firewall, ending an agent, files in use | `install.ps1`, `kiste/windows.py`, `kiste/_runtime.py`, `WINDOWS` in `kiste/settings.py` | `tests/server/test_windows.py`, on GitHub also on Windows |
| asking with an iPhone, `kiste phone` | `kiste/phone.py`, `kiste/phone.html`, `shortcut/build_shortcut.py` | `tests/server/test_phone.py`, `tests/page` |
| the app for the computer: talking, servers, sound | `client/core` (no window in it, for every system) | `cargo test` in `client`, `client/core/tests/stories.rs` |
| the app for the computer: meetings | recording, sending: `client/core/src/meeting.rs`; its pages: `client/desktop/ui/meeting.js`, like `MeetingApp` on the box | `client/core/tests/meetings.rs`, `tests/page/client.mjs` |
| the app for the computer: asking, dictating, meetings, kids mode on one screen, older conversations and what they were about | `client/desktop/ui/modes.js`, `conversations`, `Summaries` in `kiste/conversation.py` | `tests/page/client.mjs` |
| the app for the computer: dictations, the switch that turns everything into text | `client/desktop/ui/dictation.js`, `Dictates` in `client/core/src/engine.rs`, the texts at the server: `Texts` in `kiste/dictation.py` | `tests/page/client.mjs`, `client/core/tests/stories.rs` |
| dictated to the box, inserted on the computer: only the owner, only now, only once, and which computer | `kiste/cursors.py`, `DICTATE_TO` in `kiste/lang/<code>`, `is_owner` in `kiste/voices.py`, chosen on the box: `cursor_target.c`, in the app: `DictateTo` in `client/core/src/engine.rs`, `choices` in `client/desktop/ui/modes.js`; `client/core/src/remote.rs`, `untouched` in `client/desktop/src/paste.rs` | `tests/server/test_cursors.py`, `client/core/tests/stories.rs`, `tests/box/test_cursor.c`, `test_engine.c` |
| the app for the computer: installing it, updating, the package for a release | `install/app.sh` for everybody, `kiste/app.py` connects it with this server, `connect` in `client/desktop/src/settings.rs`; `install/app-release.sh`, `.github/workflows/app.yml` | `tests/server/test_app.py` |
| the app for the computer: setting up the server, in a terminal | `client/desktop/src/terminal.rs`, `server_first` in `client/desktop/ui/app.js`; it connects by itself: `connect_later` in `lib.rs` | `cargo test`, also on Windows, `tests/page/client.mjs` |
| connecting something new: `kiste connect`, the line with address and token | `kiste/connect.py`, taken apart also in `client/core/src/link.rs` and `editServer` in `box_service/setup.html` | `tests/server/test_connect.py`, `tests/page`, `cargo test` |
| what `kiste setup`, `kiste connect` and the commands behind them ask in German | `kiste/lang/de/setup.py`, `tr` in `kiste/terminal.py`; in the code they are English | `tests/server/test_static.py`, `tests/server/test_terminal.py` |
| the app for the computer on Windows: inserting, the window that leaves the cursor and has no frame of the system, `kiste-setup.exe` | `paste_windows.rs`, `panel_windows.rs`, `tauri.windows.conf.json`, `get_setup` in `kiste/app.py` | `cargo test` on Windows, `tests/server/test_app.py` |
| the app for the computer: its designs, made from those of the box | `client/designs.py` writes `client/desktop/ui/designs.js`, `design.js` | `tests/server/test_static.py`, `tests/page/client.mjs` |
| the app for the computer: window, settings, key, symbols | `client/desktop`, looks like the screens of the box, `client/desktop/ui` | `tests/page/client.mjs`, with `SHOT=<folder> tests/page/run.sh` it keeps pictures |
| a setting | read it with `settings.str("table.key", default)`, explain it in `config.example/kiste.toml` | `tests/server/test_settings.py` |
| recording, sending, reading out on the box | `box/firmware/components/VoiceApp/voice_engine.c` | `tests/box/test_engine.c`: one story each |
| recordings that wait | `box/firmware/components/VoiceApp/rec_queue.c` | `tests/box/test_queue.c` |
| the start screen, tiles, idle picture. The switch ask, dictate, meeting, kids: `modes_view.c`; its colours and the button: `ui_look_t`, `ui_ball_create` in `box_ui` | `box/firmware/components/UsageApp/` | `KISTE_LOOKS=1 tests/view/film.sh --stills` draws and taps it |
| older conversations and dictations on the box | `box/firmware/components/HistoryApp/` | `tests/box/test_history.c`, `tests/view/view.sh` |
| the app for the iPhone: widget, Lock Screen, Siri, headset | `client/ios`, `Live.swift` is where a tap arrives; `client/desktop/src/phone.rs` gives it to the same engine and tells the widget what to show | `client/ios/test.sh` on a Mac: its parts and buttons in `client/ios/Units`, a real finger in `client/ios/Tests/Tour.swift` |
| the app for Android: widget, notification, tiles, headset | `client/android`, `Live.kt` is where the news arrive; `client/desktop/src/phone_android.rs` is the way there and back | `tests/android/run.sh` with a running emulator: `client/android/app/src/androidTest` |
| the website, English and German | `site/lang/<code>.json` (texts), `site/page.html`, `site/style.css`; the screens in `site/screens` are made with `KISTE_LANG=de KISTE_LOOKS=1` and the program of `tests/view/film.sh --stills` | `tests/server/test_site.py`, `tests/page/site.mjs`; `site/build.py`, then look at `site/_site` |
| reading an earlier answer out again: the parts of its job are still there | `job` in `conversations()`, `kiste/conversation.py`; `ve_read_again` in `voice_engine.c`, `Command::Read` in `client/core/src/engine.rs` | `tests/server/test_conversation.py`, `tests/box/test_engine.c`, `client/core/tests/stories.rs` |
| a settings page; a value of its own goes into `box_config`, like `cfg_done_sound` | `box/firmware/components/Settings/ui/`, its rows: `SettingsUI.hpp` | the rows: `tests/view/view.sh`, the page itself only on the box |
| the setup page for the phone | `box/firmware/components/box_service/setup.html`, `box_config/setup_api.c` | `tests/page` |
| texts of the box | English in the code inside `tr("…")`, others in `box/firmware/components/box_config/lang/` | `tests/server/test_static.py` |
| the short manual for users, a PDF of at most five pages: check it whenever something changes that users see, say or hear | `docs/manual/lang/<code>.json`, every language; `docs/manual/build.sh` prints it | `tests/server/test_static.py`, `docs/manual/build.sh` |
| a value of the box that can be changed without new firmware | `box_config/include/box_tune.h`, `SETTINGS` in `kiste/box.py`, `config.example/kiste.toml` | `tests/box/test_config.c`, `tests/server/test_static.py` |
| battery, sleep, keys | `box/firmware/components/box_power/box_power.c`, `VoiceApp/key_logic.c` | `tests/box/test_key.c` |

## Commands

```
uv sync                                                   once
uv run pytest tests/server -q                             server, 20 s
tests/box/run.sh                                          firmware logic on the PC, needs box/idf.sh reconfigure once
tests/box/run.sh <story>                                  one story with the log of the box
tests/run.sh                                              everything without a device, before every commit
tests/client/run.sh                                       the app for the computer in its real window, and cargo test (Docker), 3 min
tests/android/run.sh                                      the app for Android, with a running emulator, 5 min
client/ios/test.sh                                        the app for the iPhone, on a Mac with a running simulator, 5 min
tests/coverage.sh [server box page client android]        which lines the tests run: a table, and a page with every line
uv run --env-file .env python -m kiste.check brain NAME   try an adapter
uv run --env-file .env python -m kiste.check target NAME  try a program to dictate into
uv run python -m kiste doctor                             what is wrong, and what to do about it
uv run python -m kiste ask "What time is it?"             ask the running server without a box
uv run python -m kiste restart                            restart the running server when nobody is waiting
tests/view/view.sh                                        draw the screens, then look at ~/.cache/kiste/view/en/<design>/all2.png
tests/view/film.sh --stills                               every design in one picture, ~/.cache/kiste/view/film/designs.png
docs/manual/build.sh                                      the short manual as PDF, ~/.cache/kiste/manual
box/build.sh                                              build the firmware (Docker); "push" also installs it
```

You can see the pictures: draw a screen, look at it, correct it. That is much faster than building for the box.

## Rules

- English in code, comments, logs and documents. What users see or hear exists in every language: `kiste/lang/<code>`, `box_config/lang`.
- No names of vendors outside of adapters, `test_static.py` looks for them. A new agent is one new file. The box knows no vendor at all.
- **The box and the app for the computer are alike** wherever it makes sense: the same apps, settings, names, order and voice commands. Something new for one
  is planned for both. They differ only where the device demands it.
- Nobody's personal data in the repository: own things belong in `config/`, `.env` and `extensions/`, which Git ignores.
  List your names and places in `config/private-words.txt`, then a test looks for them.
- **Nothing in `voice_engine.c` may block the voice key.** Network only through `http_open`, `http_send`, `http_status`, `http_body`,
  waiting only through `pause_ms`.
- **In doubt it is not the owner.** Changes to `voices.py` or the kids mode must never let more voices through by mistake.
- A fixed bug gets a test that fails without the fix.
- `tests/flow/golden` records real conversations. If one changes, read the difference before you accept it with `FLOW_WRITE=1`.
- The protocol only grows: old boxes talk to new servers and the other way round.
- Short code, few dependencies. Comments say why, not what.

## Traps

- Secrets are taken out of `os.environ` at the start, so that no agent inherits them. They are in `settings.env`.
- `print` or a log line with what somebody said does not belong in the server log.
- Changing a prompt in `kiste/lang` changes nearly every golden record. That is expected; look at one of them, then accept all.
- `av` stays below 16 as long as faster-whisper needs it.
- On the box, a callback of the display must never wait: no network, no card, no flash. `lv_*` functions need the lock of the display when they are called
  from another task (`LvLockGuard`).
- A task whose stack is in PSRAM must not write to flash (NVS): the box crashes. Such tasks are started with `MALLOC_CAP_SPIRAM`.
- Every start of the box costs battery and trust. Try the logic in `tests/box` and the screens in `tests/view` first.
