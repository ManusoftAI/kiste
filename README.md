![Kiste. 100% organic open source. Free-range code. No wake word added. May contain traces of bugs.](docs/banner.webp)

# Kiste

A small box you talk to (the **Kiste**, German for box) and the program it talks to (**Kiste Server**). Press the
button, ask, and the AI agent on your own computer answers out loud. It can do what the agent can do there: read your
notes, look into your projects, search the web, change files.

**No box? Start with your computer or your iPhone.** Install the server, say yes to the app, ask. Or run `kiste connect`, choose the iPhone and scan the code. [The box can come later, or never](#with-or-without-the-box).

[![Somebody asks the Kiste about the garden shed](docs/kiste.webp)](docs/kiste.mp4)

<sub>Rendered from the real screens of the box. Click for the version with sound.</sub>

![Three photos of the box: start screen, listening, reading out an answer](docs/photos.webp)

<sub>And in real life, here speaking German.</sub>

Speech recognition and speech output run on your computer. Only the text goes to the language model you choose.

Box and server speak English and German. Another language is one file each, see [docs/extend.md](docs/extend.md#a-language).

[![The five designs, each with start screen, thinking and answer](docs/designs.webp)](docs/designs.md)

<sub>Five designs are built in. Your own is a text file on the memory card: [docs/designs.md](docs/designs.md).</sub>

## Just say it

No settings file, no app, no exact wording:

| You say | What happens |
|---|---|
| **"Learn my voice"** | It reads out five sentences, you repeat them, and from then on [it only works for you](docs/server.md#whose-voice). |
| **"Turn on the kids mode"** | Everybody else gets a [patient learning helper](docs/server.md#kids-mode), locked away from your files. Only your voice can switch it. |
| **"Set up a second brain for me"** | It asks a few questions, then [keeps your notes](docs/second-brain.md) and finds them again. Already have some, for example an Obsidian vault? Name that folder when you install. |
| **"Start a meeting"**, "Louder", "Connect me to the Mac" | The box [does it itself](docs/using.md#things-to-say). |
| **"Let's start a new conversation"** | It forgets what you were just talking about. |

"Kiste, my voice you must learn" works as well. Tested, it was. In German, too: "Meine Stimme lernen, du musst."

## What it does

- **Answers while it still thinks:** the first sentence is read out while the agent is working on the rest. Interrupt it at any time.
- **Works:** with Claude Code or Codex it reads and changes files, searches the web and uses what you have connected there, such as your calendar.
- **Records without a connection.** The memory card keeps what you say until the server can be reached again.
- **One key, no wake word.** Nothing is recorded before you press. Also with a dark display, also out of deep sleep.
- **Writes the minutes:** it records a meeting, writes down who said what, and you [talk about it](docs/using.md#meetings): decisions, tasks, who is who.
- **Runs at home:** speech recognition and voices on your computer, WireGuard in the box for the way home.
- **Changes itself:** ask the agent for another voice, a new design or a new app. [It knows where to start](AGENTS.md).
- Several servers, five designs, a quota display, updates over Wi-Fi. All of it: [docs/using.md](docs/using.md).

## With or without the box

The server does the thinking and the talking, so it is useful alone. Box, app and iPhone can be used side by side and share one conversation.
`kiste connect` on the computer of the server connects each of them.

| | Box | App for Mac and Windows | iPhone |
|---|---|---|---|
| Ask with | one key, also out of deep sleep | a key that works in every program | "Hey Siri, Kiste", the action button or an icon |
| Same agent, same voices, first sentence while it still thinks | yes | yes | yes |
| Dictation: what you say becomes text | yes, also into the computer | [yes, into any program](client/README.md) | no, but you can dictate the question |
| Record meetings, with minutes | yes, with a microSD card | yes | no |
| Interrupt an answer | yes | yes | no |
| Older conversations | yes | yes | no |
| Keeps recordings while the server cannot be reached | yes, with a microSD card | meetings only | no |
| Away from home | WireGuard is built in | with WireGuard on the computer | with WireGuard on the phone |

For anything else there is `kiste ask` on the computer, and [the protocol](docs/protocol.md):
one HTTP call with a recording or a text, which any device can send. Other phones than the iPhone are not supported yet.

## What you need

- **Something to ask with:** a Mac or Windows computer, an iPhone, or the box, a Waveshare ESP32-S3-Touch-AMOLED-2.16 with a battery. A microSD card for it is
  optional; with one, recordings survive when the server cannot be reached.
- **A computer at home that stays on:** a Mac with Apple chip and macOS 14 or newer, Windows 10 or 11 with a processor of Intel or AMD, or Linux. 8 GB of memory, 6 GB of
  disk, no graphics card.
- **A language model,** one of:

| `brain` | What it is | Can work with files and tools |
|---|---|---|
| `claude-code` | Claude Code with your login | yes |
| `codex` | OpenAI Codex with your login | yes |
| `openai-compatible` | OpenAI, OpenRouter, Mistral, or a model on your own computer (Ollama, LM Studio, llama.cpp) | no, it only talks |

## Before you start: what it may do

With `claude-code` and `codex` the agent acts on your computer, with your rights, and you ask it by voice. Give it a folder
of its own, keep the token secret, and do not make the port reachable from the internet. For the way home use
WireGuard; the box has it built in. `[owner] instructions` is the place for your own rules. The server asks the agent to
check back before it deletes or sends something, but that is a request to the model, not a lock.

## Install

```
curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.sh | bash
```

On Windows load [kiste-setup.exe](https://github.com/ManusoftAI/kiste/releases/latest/download/kiste-setup.exe) and start it with a double click. That is the [app](client/README.md): **Set it up** there opens a terminal
and starts the installer in it. Windows may warn about an unknown publisher, because the project does not pay for a certificate: *More info*, *Run anyway*.
Or without the app, in PowerShell from the start menu:

```
irm https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.ps1 | iex
```

This works without sudo, and everything ends up in the folder `kiste` of your user folder. Windows asks for an administrator once, to let the box, your phone and other computers through its
firewall. It finds out which language models you have, asks a few questions,
loads the rest (up to 4 GB), starts the server together with the computer and tries it out with a real question.

**Then connect what you want to talk to.** The installer asks about all three. Later, `kiste connect` on the computer of the server asks which one, and shows what it needs:

- **The app on the computer of the server:** hold a key and talk, or [dictate into any program](client/README.md). Nothing to connect, `kiste app` does it.
- **The app on another computer:** get the app there and paste the line that `kiste connect` shows. On Windows the app is `kiste-setup.exe` again, on a Mac:

  ```
  curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install/app.sh | bash
  ```

- **An iPhone:** scan the code in the terminal, the page behind it explains the rest.
- **The box:** connect it with a USB cable, choose your Wi-Fi, type its password, done. The server runs on another computer than the one with the cable, or there is no
  cable? [That works too](docs/using.md#setup-page). Several boxes share one conversation, and each reads out the answers to its own questions.

After that the box updates itself from your server.

**On Windows** it runs directly, without WSL or Docker, and only while you are logged in: `kiste setup` can keep the computer awake.

Do you prefer to look first? `git clone https://github.com/ManusoftAI/kiste ~/kiste`, read [`install.sh`](install.sh), then start it there, on Windows [`install.ps1`](install.ps1).
Without questions, for scripts and agents: `./install.sh --yes --name Anna --place work --folder ~/notes`, all options with `--help`.

| Afterwards | |
|---|---|
| `kiste setup` | change an answer |
| `kiste connect` | connect a box, the app on another computer, or an iPhone |
| `kiste app` | the app for this Mac or Windows computer, or its newest version |
| `kiste box`, `kiste phone` | set up a box over USB, an iPhone, without being asked which |
| `kiste ask "What time is it?"` | ask on the computer |
| `kiste doctor` | find out what is wrong and what to do |
| `kiste logs`, `kiste restart` | watch the server, restart it |
| `kiste version`, `kiste update` | which version you have, get the newest one, for the box and the app as well |
| `kiste uninstall` | stop it and remove it from the autostart |

## Set up the box without a cable

On its first start the box opens its own Wi-Fi and shows a QR code. Your phone opens the page behind it: Wi-Fi networks, up
to four servers with a connection test, WireGuard from a `.conf` file, and the language. Later you find the page under Settings → Setup. It
is only there while the box shows it, and it never gives out saved passwords.

You can also build the firmware yourself: `box/build.sh` (needs Docker, no ESP-IDF). `kiste box` then takes yours.

## Settings

Everything about you is in `config/` and `.env`, which are not in Git.

- `config/kiste.toml`: all settings, each one explained in [`config.example/kiste.toml`](config.example/kiste.toml)
- `config/owner.md`: [your own instructions](docs/server.md#your-own-instructions) for the model
- `config/pronunciation.txt`: words the voice gets wrong
- `config/words.txt`: words and names the Kiste keeps [hearing wrong](docs/server.md#words-it-should-know)

Any setting can also come from the environment: `[piper] voice` is `KISTE_PIPER_VOICE` there. Typing mistakes show up in the
log after the start, and `kiste doctor` tells you as well.

## Extend it

Language model, speech recognition, speech output and language are adapters with small contracts, all in
[`kiste/contracts.py`](kiste/contracts.py). The smallest language model has twelve lines. With `usage()` it can also fill the quota tile
on the box. The box knows no vendors, so a new one needs no new firmware.

- [AGENTS.md](AGENTS.md): how everything fits together, where to change what. For coding agents and people in a hurry
- [docs/extend.md](docs/extend.md): a new model, voice, speech recognition, language or app for the box, step by step
- [docs/protocol.md](docs/protocol.md): the HTTP interface, for your own device or app
- [docs/server.md](docs/server.md): how it works inside, tests, firmware
- [CONTRIBUTING.md](CONTRIBUTING.md), [SECURITY.md](SECURITY.md)

`tests/run.sh` runs all tests, without a box and without a network.

## License

[AGPL-3.0-or-later](LICENSE), with an exception for Espressif's libraries in the firmware: [NOTICE.md](NOTICE.md).

Free for everybody, companies included, as long as you follow the AGPL: whoever passes on the Kiste, or offers a changed version over a
network, has to offer the source code as well. If that does not fit your product, there is a [commercial license](COMMERCIAL.md).
You may build, change and sell it. If you pass on a changed version or offer it as a service, its source has to be open too.
The name, the logo and the pictures are not included: [use your own](NOTICE.md#name-logo-and-pictures) for your own product.
