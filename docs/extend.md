# Extending the Kiste

Your coding agent can do all of this for you. Open it in the folder of the Kiste and say, for example: "Read docs/extend.md and make dictating work in nano."

| You want | You write | Where |
|---|---|---|
| [another language model](#a-language-model) or agent | `ask()` | `extensions/<name>/adapter.py` |
| [another speech recognition](#speech-recognition) | `transcribe()` | `extensions/<name>/adapter.py` |
| [another voice](#a-voice) | `speak()` | `extensions/<name>/adapter.py` |
| [another language](#a-language) | sentences and a few rules | `extensions/<code>/language.py`, `lang/<code>.h` for the box |
| [an app for the box](#an-app-for-the-box) | a component in C or C++ | `box/firmware/components` |
| [dictating into another program](targets.md) | a text file, no code | `extensions/targets/<name>.toml` |
| [another design](designs.md) | a text file | memory card |
| [another device](protocol.md) instead of the box | anything that speaks HTTP | |

The contracts are in [`kiste/contracts.py`](../kiste/contracts.py), with every rule and all optional functions. The built-in
adapters in `kiste/adapters` are loaded the same way as yours, so copy from them. `extensions/` is not in Git and survives updates.
Adapters run with all rights of the server: only use code you trust.

An adapter reads its settings from its own table in `config/kiste.toml`: `settings.str("my-llm.model", "default")` belongs to
`[my-llm] model`. Keys and passwords go to `.env` as `KISTE_…_KEY` or `KISTE_…_TOKEN`; the server hides variables with these
endings from the programs it starts.

Try it without the server, this checks the contract as well:

```
uv run --env-file .env python -m kiste.check brain my-llm "What time is it?"
```

## A language model

The smallest one that works. Put it into `extensions/echo/adapter.py`, set `brain = "echo"` in `config/kiste.toml`, restart.

```python
from kiste.contracts import Capabilities, Done, Say


class Echo:
    capabilities = Capabilities()              # only talks, remembers nothing

    def ask(self, turn):
        yield Say(f"You said: {turn.text}")    # spoken at once: yield every sentence when it is complete
        yield Done()


def create(settings):
    return Echo()
```

- An endpoint that speaks the OpenAI format needs no adapter: `brain = "openai-compatible"` and its address.
- `turn.instructions` is the system prompt. Without `sessions` you get the conversation so far in `turn.history`.
- **`Capabilities` are promises.** `isolated=True` means a child may talk to it: no files, no accounts, no home network. The
  server believes you.
- Failed? Raise `BrainError("limit" | "timeout" | "session_lost" | "failed", "details for the log")`. The user hears one plain
  sentence, never your text.
- The server may close the generator in the middle. Stop your process or request in `finally`.
- Can your model take more messages while it works? Promise `follow_ups=True`, call `turn.follow_ups.open(send)` when it is ready for them and `.close()` before you
  finish. `send(text)` is called from another thread. `turn.follow_ups` is None if the user has switched it off. Without the promise, what is said meanwhile
  waits and becomes the next question.
- Can it go on in a copy of a session, while somebody else goes on with the session itself? Promise `forks=True` and look at `turn.fork`. Then a question is
  answered at once, even while recordings sent late are still being worked on. Without the promise it waits.
- Has it tools? Then offer `read(turn)`, the same without any of them, for texts of strangers such as meetings. `quick(instructions, text)` is that for a
  dictation somebody waits for: start your program, then call `text()`, it returns the text and the seconds you have. Both are optional, see `Brain` in `contracts.py`.
- `usage()` fills the quota tile of the box, see `usage_shape()`.

**An agent that is a program on this computer** describes in the same file how it is found, installed and logged in. Then `kiste setup` offers it,
`kiste doctor` checks it and `./voice-resume` opens the conversation in it. No other file has to know its name:

```python
from kiste.agent_setup import AgentProgram

SETUP = AgentProgram("my-agent", "My Agent", "myagent", "https://example.com",    # adapter, title, command, website
                     login="login", status="login status",                        # arguments; status fails if nobody is logged in
                     resume_with="resume {session}")                              # goes on in the terminal, leave it out if it cannot
```

`folder` and `program` in `[my-agent]` are then set by `kiste setup`. Run the program with `AgentProcess` from `kiste/agent_process.py`, it also ends it.
[`codex.py`](../kiste/adapters/brain/codex.py) is a complete example of about a hundred lines. Something else than a program: any object with the functions of
`BrainSetup` in `contracts.py`. Without `SETUP` you choose it with `kiste setup --brain my-agent` or in `config/kiste.toml`.

Look at `openai_compatible.py` for streaming and at `codex.py` for a program with sessions.

## Speech recognition

```python
import subprocess


class WhisperCpp:
    def __init__(self, model):
        self.model = model

    def transcribe(self, audio, language):
        r = subprocess.run(["whisper-cli", "-m", self.model, "-l", language, "-nt", "-np", str(audio)],
                           capture_output=True, text=True, check=True)
        return r.stdout.strip()                # "" if nobody spoke


def create(settings):
    return WhisperCpp(settings.str("whisper-cpp.model", "ggml-base.bin"))
```

Recordings are up to 10 minutes long. If your model takes less, cut them with `kiste.audio.pieces()` as `parakeet.py` does.
If your model takes hints, give it the words of the user: `kiste.words.WordList(settings.config / "words.txt")` returns them when you call it, and
reads the file again when it has changed.
Load big models in `load()`, it runs in the background after the start.

## A voice

```python
import subprocess


class Espeak:
    def speak(self, text):                     # one part of an answer, prepared for speaking
        return subprocess.run(["espeak-ng", "--stdout", text], capture_output=True, check=True).stdout


def create(settings):
    return Espeak()
```

Return a complete WAV file, 16-bit and mono. It should be made clearly faster than it is spoken, otherwise there are pauses. If it
raises an error, Piper speaks instead.

## A language

**Server.** Copy `kiste/lang/en/__init__.py` to `extensions/<code>/language.py` and translate: what the server says itself, the
instructions for the model, how numbers are read out. `python -m kiste.check language <code>` tells you what is missing. Then set
`language = "<code>"` and a voice for it. The speech recognition Parakeet knows 25 European languages, `whisper` almost all.
What `kiste setup` asks in the terminal is in `kiste/lang/<code>/setup.py`, German is the example. It only counts there, not in `extensions/`.

**Box.** Copy `box/firmware/components/box_config/lang/de.h`, translate the right-hand column, and add the file in `box_lang.c`
next to it. The code holds the English texts, `tr("…")` looks up the others. The setup page for the phone has its texts in
`box_service/setup.html`. `tests/run.sh` finds texts that are missing. The fonts have the letters of Western Europe; for others
change the list in `box/fonts.sh` and run it.

If others can use it as well, send it to us: into `kiste/lang/<code>/` instead of `extensions/`.

## An app on the server

An app is a folder in `kiste/apps/` with a function `create(host)`. It gets a `Host` with everything it may use: its own folder in
`data/`, the ears, the voiceprint, the language model without tools, a memory. It gives back `start()`, `routes()` for its
calls below `/api/box/<name>`, and `topic(key)` for conversations about something (`about=<name>:<key>` in `/api/ask`). With `play` in the
topic, `[[play <key>]]` in an answer becomes a sound of the app. The contract is
[`kiste/apps/__init__.py`](../kiste/apps/__init__.py), `kiste/apps/meetings/` the example. The rest of the server knows no app by name, a test
watches that. Texts of an app are in the app, in every language it knows, otherwise English.

## An app for the box

`MeetingApp` shows how an app gets something from its server part while the box sleeps: `box_power_set_alarm_cb()` wakes it up in the dark,
`box_power_alone()` says that nobody is there, `ve_gong()` tells the user, `box_power_alone_done()` lets it sleep again.

An app is an ESP-IDF component with a class derived from Brookesia's `systems::phone::App`. `ServerApp` is small and a good model.

1. Copy the folder `box/firmware/components/ServerApp`, rename it and the class.
2. Add the name to `BOX_ALL_APPS` in `box/firmware/box_apps.cmake` and to `main_requires` in `main/CMakeLists.txt`.
3. In `main/main.cpp` include it, add it to `shortcuts`, and give it a tile: `start_screen_add_tile(symbol, title, app, status, icon)`.
   It appears among the apps, behind the four squares on the start screen. `status` writes the small lines on it, for example what is new, and may be `nullptr`.
4. Texts in English inside `tr("…")`, the translation in `lang/de.h`. Colours and fonts from `box_ui.h`, so that every design fits.

Rules that keep the box quick:

- **Nothing may block the voice key.** The screen belongs to one task: no network, card or flash access in callbacks of the display.
  Load in a task of your own; a timer of the display then shows the result, as `ServerApp` does.
- Memory: large things to PSRAM (`heap_caps_malloc(…, MALLOC_CAP_SPIRAM)`), internal memory is scarce.
- Logic without hardware goes into plain C and gets a test in `tests/box`; screens into a `*_view.c`, so that `tests/view/view.sh`
  can draw them on the PC.

Build and install: `box/build.sh push`, see [server.md](server.md#firmware).
