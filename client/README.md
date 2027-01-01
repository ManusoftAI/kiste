# The app for the computer

A small window that does what the box does: talk to your server, hear and read the answer. And it writes for you: **dictate into any program.**
For the Mac and for Windows. Linux compiles the same code, but dictation does not insert anything there yet.
The same code is also an [app for the iPhone](#the-iphone) and one [for Android](#android), each with a widget. So far you have to build these two yourself.

## Install

### Mac

With Apple chip and macOS 14.2 or newer. If the server runs on it, the installer of the server asks whether you want the app, and connects it. Later: `kiste app`. Without a server on this Mac:

```
curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install/app.sh | bash
```

Then paste the connection: run `kiste connect` on the computer of the server, choose *The app on another computer*, and copy the line. The app goes to `/Applications`, or to `Applications` in your own folder if you may not write there.

- **Newer version:** `kiste update` gets it if the app is not open. Or run the line above, or `kiste app`, again. It never closes the app: it might be recording.
- **Loaded with a browser, macOS refuses to open it:** Apple only vouches for developers who pay for an account. The line above does not have this problem, it checks the package itself.
- **Remove it:** move the app to the Trash. Its settings are in `~/Library/Application Support/io.github.manusoftai.kiste`.

### Windows

Windows 10 or 11 with a processor of Intel or AMD. Load [kiste-setup.exe](https://github.com/ManusoftAI/kiste/releases/latest/download/kiste-setup.exe) and start it. It is installed for you alone, without an administrator.
Windows may warn about an unknown publisher, the project does not pay for a certificate: *More info*, *Run anyway*. Whoever wants to check the file first: its SHA-256 is beside it, with `.sha256` at the end.

At the first start it needs a server:

- **Set it up:** opens a terminal with the installer of the server, the same as in the [README](../README.md#install). It asks its questions there, loads up to 4 GB, and at
  the end asks the server a first question itself. The app then connects by itself. If it breaks off, begin again: it goes on where it stopped.
- **I have one:** run `kiste connect` on the computer of the server, choose *The app on another computer*, and paste the line it shows.

The page draws the frame of the window itself, so that it looks as on a Mac. The corners are round since Windows 11.

Newer version: `kiste update` or `kiste app` if the server runs here, otherwise load the setup again. Remove it: Windows settings, *Apps*. The server stays: answer *no* in `kiste setup` when it asks about starting with the computer, then delete the folder `kiste` in your user folder.

## Use

The start looks like that of the box: the button to talk, below it the quota of your language model, the server in use and the settings. A click on the quota
shows it as the box does, another click asks again. The arrow or Escape leads back from an answer.

The [designs of the box](../docs/designs.md) are there, too: settings, *Window*, *Design*. They change colours, corners, font, wave and background; where things are stays the same.
Your own designs from the memory card of the box do not count here yet.

- Several servers are possible, one is in use: settings, *Server*, *Add a server*, and paste the line that `kiste connect` shows there: `http://…#…`. If the name of the server is not found, take the second line, with the number.
- **Talk: ⌃ Space.** Hold it, or press it shortly to start and once more to send. Works in every program.
- **Dictate: ⌥ Space.** The same, but what you say appears where the cursor is. The server recognises it and lets the brain correct what was misheard,
  punctuation and "uh"; that takes a few seconds. If the brain is too slow or changes too much, you get what was heard. Without correction: Settings → Keys.
- Both keys can be changed under Settings → Keys. On Windows and Linux they are Ctrl Alt K and Ctrl Alt D.
- It uses the microphone of the system, Settings → Microphone chooses another one. A Bluetooth headset takes a moment to begin: talk after the tone.

It also works with the key for questions, if you begin with "Dictate": "Dictate Dear Anna, …". That takes a server of the same age.

Say **"Enter"** as the very last word ("… see you tomorrow. Enter"), and the key is pressed after the text, to send a message in a chat. Without it dictation never
presses Enter, nor if the text could not be inserted, and "confirm with Enter" stays text. If you have changed to another program meanwhile, or the cursor is in a field for a password, nothing is inserted: the text is
in the clipboard and in the window. Otherwise the clipboard is afterwards what it was before. The server never keeps the recording, and the text for 7 days.

### One screen for everything

The switch at the top says what becomes of your words: **Ask** gets an answer, **Dictate** makes text of them, **Meeting** records a conversation. Two fingers to the side change it as well.
That is for the big button in the window: the two keys always do the same, one asks, the other dictates.
A click on **Ask** while it is chosen shows the other way to ask: **Kids**, the [kids mode](../docs/server.md#kids-mode), whoever speaks. The button below leads to what was before: conversations, dictations, recordings, and what was asked in the kids mode. An older conversation shows what it was about; it can be read again, the arrow beside a question [reads its answer out once more](../docs/using.md#hear-an-answer-again), and
**Go on with it** makes the next question belong to it, on the box too. Dictation and the kids mode end when the window is closed. The four squares at the bottom lead to the apps, so far to the choice of the server.

The bar below an answer says whether [more is to come](../docs/using.md#talk): a wave while it speaks, three moving dots while the agent is still at work, and the microphone on a filled button when it is your turn.
**Sound at the end**, under Settings → Speaker, adds three notes to that.

Move the window by its upper edge or by any free place in it. A click into the window leaves the cursor in the program you are writing in. The window takes the keyboard only for the fields in the settings, or if you open the Kiste itself
through its symbol. To copy a part of an answer, select it and click it with the right button.

### By voice

As on the box: "Connect me to the Mac", "Start a meeting", "Show my meetings", "Open the dictations", "Open the settings", "Go to the start screen", on a Mac also
"Louder" and "Quieter", which change the volume of the computer. It happens as soon as the answer has been read out. With the key to dictate, or the button while it is switched to **Dictate**, such a sentence is text like any other.

### Dictations

**Dictate** on the start screen, and behind **Dictations** the texts of the last 7 days, from all your devices at this server. A click shows all of one, and
each has three buttons: copy it, insert it where the cursor is, delete it. While it is switched to **Dictate**, the big button dictates, too. The text goes where the cursor is:
into the program you were in before the click. And into the list in any case: the text you just dictated stands below the big button, a click on it leads there. The key to talk still asks a question.

#### Changing what stands there

**Experimental:** it does not work in every program yet, and sometimes the model takes your wish for new text. Then *Undo*, or change it by hand.

Dictate as always, with the key or the button of the box. There is no other key for it:

- **Mark something and say what should become of it:** "shorter", "write that more casually", "in English", "replace it with …", "put that in quotes", or simply the new words. The result takes
  the place of what is marked.
- **Mark nothing, and it is about your last dictation:** "not Tuesday, Wednesday", "add at the end that I am bringing cake", "delete the last sentence", "delete that". Whether you go on
  writing or mean the text before is decided by the model; in doubt it is new text.
- **"Undo that"** brings back what was there before, as does **Undo** in the window below the button.
- Nothing is replaced unseen: if the text is not there any more exactly as it was written, everything stays and the new version is in the clipboard. In a terminal the last dictation can
  only be changed as long as nobody has pressed a key or a button of the mouse since (on Windows not even moved it), so with the box.

Signs and smileys can be said, too: "in single quotes 2.5", "in brackets see below", "grinning smiley".

For this, what is marked goes to the model that corrects your dictations, and so does the last dictation of the past 15 minutes in the same program. `change = false` under `[dictation]` switches it off.

#### Programs that need something special

Dictating works in every program that can paste. If one needs other keys, another style or is a terminal, a small text file at the server says so, without any code: a
[target](../docs/targets.md). There are some for terminals, code editors, e-mail and Slack. Your coding agent writes more of them: *"Read docs/targets.md and make dictating work in nano."* Settings, *About*, shows the program,
the title of the window and the target of your last dictation; the title never leaves the computer.

#### On another computer

If the app runs on a second computer with the same server, and **Insert from elsewhere** is on there, **Dictate** gets a small arrow: a second click on it opens the choice of where your text goes,
*Here* or one of the other computers, whose name is then on the big button. That counts for everything you dictate in this app, also with the key while the window is closed, and for inserting an older text. After 30 minutes without a dictation it is *Here* again. If the chosen computer is
missing, the text stays with the dictations and appears nowhere else. For one text only, say it: "Dictate to Windows: Dear Anna, …".

That is also the way if you control one computer from the other, over remote desktop or in a browser: choose the one with the cursor.

#### From the box

Settings, *Keys*, **Insert from elsewhere**: then what you dictate to the box, or on another computer for this one, appears here, where the cursor is, also with the window closed. Switch the box to **Dictate**, or begin with "Dictate": "Dictate Dear Anna, …".
While the box is switched to **Dictate** it shows the computer the text goes to, and afterwards whether it was inserted; otherwise the text is with the dictations. The app has to be running, both have to use the same server, and it is off until you switch it on. On a Mac and on Windows.

- Only your voice does that, as long as the server [checks voices](../docs/server.md#whose-voice).
- Nothing is written while the screen is locked, the cursor is in a field for a password, or nobody has touched the computer for 30 minutes, and never what the box recorded without a network and sent later.
- With several computers it is the one you used last. The box shows its name on the big button. As soon as two computers wait, a second tap on **Dictate** opens the choice: *Auto* is the one used last, below it is each
  of them. A chosen one gets every text, also after 30 minutes without a touch; if it is not there, the text stays with the dictations and never goes to another. After 30 minutes without a dictation it is *Auto* again.
- For one text only, say it: "Dictate to Windows: Dear Anna, …", also to the app on another computer. If you have two Macs, give one of them a name in its settings, *Keys*, one word that can be said: "Dictate to Office: …".
- If you control one computer from another, over remote desktop or in a browser, both count as used: choose the one with the cursor.

### Meetings

**Meeting** on the start screen works as [on the box](../docs/using.md#meetings): ask everybody first, one click starts,
holding the button for 2 seconds ends it, and the server writes it down. Under *Recordings* are all meetings of this server, those of the boxes too; open one to talk about it.

- It records the microphone. What comes out of the computer, like the others in an online meeting, is not in it, unless the loudspeaker is on.
- You can go on working, dictate and ask meanwhile. A red dot at the top says that it is recording, and leads back to it.
- It is on the disk at once, about 6 MB a minute until five minutes are complete, then 2 MB. If the app or the computer dies, only the last moment is missing.
- It goes only to the server that was in use when it began, and waits here until that answers. The copy here is deleted when everything is written down.
- If the headset is unplugged, it goes on with the next microphone.
- When it is written down, there is the gong, not between 22:00 and 8:00 nor with the sound off, and the meeting opens unless you are doing something else.

On Windows a program that runs as administrator takes no text from others: it is then in the clipboard and in the window.

macOS asks twice, for the microphone and, with the first dictation, under Privacy & Security → Accessibility. It remembers that for all published versions. If you
[build it yourself](#build) it forgets both every time: remove the old entry there with "−", then allow it once more.

The server needs `POST /api/dictate`, see [the protocol](../docs/protocol.md). An older one still talks, but cannot take dictation.

## Build

Rust and `cargo install tauri-cli`, then in `client/desktop`: `cargo tauri build`. The app is in `client/target/release/bundle/macos`, on Windows the setup in `bundle/nsis`.
For a release `.github/workflows/app.yml` does that with `install/app-release.sh`, signed with the certificate of the project. With a certificate of your own (`install/app-certificate.sh`)
macOS remembers its permissions for your builds, too.

| | |
|---|---|
| `core` | everything without a window: server, sound, order of the answers, dictation. `cargo test -p kiste-core`, and with the real window: `tests/client/run.sh` |
| `desktop/src` | window, menu bar, keys, `paste.rs` inserts the text, `panel.rs` leaves the cursor where it is, both with a file of their own for Windows; `terminal.rs` opens a terminal to set up the server |
| `desktop/ui` | what the window shows, `tests/page/client.mjs` tries it out |

## The iPhone

The window is the same as on the computer. The point of the app is its **widget**, though: you ask, dictate, record a meeting and read the answer on the Home Screen, and the app stays closed.
It needs iOS 26 or newer and is not in the App Store yet. So far it has only been tried in the simulator, not on a real iPhone, and not with real AirPods.

| Where | What it can do |
|---|---|
| Widget, large | Everything: ask, dictate, meeting, kids; the answer to read, a tap on it turns the page; pause, stop, read it again, new conversation, sound, next server, quota |
| Widget, medium and small | The same with less text, or only the button |
| Lock Screen, while it is at work | What it is doing, the text of the answer, send, pause, stop |
| Lock Screen, beside the clock | Begin to talk. What it says there never shows an answer |
| Control Center, or the two places at the bottom of the Lock Screen | *Ask* and *Dictate* |
| Siri and shortcuts | "Talk to Kiste", "Ask Kiste". As a shortcut also for a tap on the back of the phone: Settings, Accessibility, Touch, Back Tap |

- **Connect it with one tap:** `kiste phone` on the computer of the server shows a code. Scan it with the camera, and on the page that opens tap *Connect the app*. The app shows the address and asks before it connects.
- **Tap to begin, tap again to send.** A widget does not notice how long a finger stays on it, so holding the button does not work there. In the app it does.
- **The first tap** opens the app, because only an app can ask for the microphone. If the system does not let the widget listen later either, the app comes to the front and listens there.
  Settings, *Info* shows what the system said the last times.
- **A dictation is copied**: an iPhone lets no app write into another one. Hold the finger on the field, *Paste*.
- **AirPods and other headsets:** press the stem to pause the answer and go on, press it while you talk to send, press it twice for the next question, also in the middle of an answer. After an answer one press begins the
  next question, until you play music: the system gives the button to whatever played last.

Build it on a Mac with Xcode, Rust with the target `aarch64-apple-ios`, and [XcodeGen](https://github.com/yonaskolb/XcodeGen):

```
client/ios/build.sh sim                       # for the simulator, needs no account
KISTE_TEAM=ABCDE12345 KISTE_ID=com.example.kiste client/ios/build.sh phone     # signed, onto the connected iPhone
```

The team is shown in Xcode, Settings, Accounts. With a free Apple account the app works for seven days, then build it again. `ios/Shared` belongs to the app and to the widget, `ios/App/Live.swift` is where a tap arrives,
and `desktop/src/phone.rs` hands it to the same engine the computer uses. `ios/test.sh` tries all of it out in the simulator, with a real finger on the widget.

## Android

The same window again, and the same widget: ask, dictate, record a meeting and read the answer on the Home Screen, while the app stays closed. It needs Android 12 or newer and is not in a store.
So far it has only been tried in the emulator with Android 16, not on a real phone, and not with a real headset.

| Where | What it can do |
|---|---|
| Widget | Everything, in three sizes: pull it larger or smaller. The answer can be scrolled, what is being read out is bright |
| Notification, also on the Lock Screen | Send, discard, pause, stop, the next question. From Android 16 on also a small sign beside the clock |
| Quick Settings, beside the switches for Wi-Fi and light | *Ask the Kiste* and *Dictate*. On the Lock Screen they open the large widget, without unlocking |
| A long press on the icon | Ask, dictate, meeting |

- **Connect it with one tap:** `kiste phone`, scan the code, *Connect the app*, as on the iPhone.
- **The widget:** Settings, *Widget*, *Add to the Home Screen*. The two tiles are behind the pencil in the Quick Settings.
- **On the Lock Screen** whoever holds the phone can ask with the tile, and hear the answer. If you do not want that, leave the tile out. Whether the notification shows the answer there is a setting of Android.
- **A dictation is copied**, as on the iPhone.
- **Headsets:** press once to pause the answer and go on, or to send while you talk. Press twice for the next question.

With Docker nothing else has to be installed, the first time takes a while:

```
client/android/docker.sh             # client/android/build/out/kiste-phone.apk
client/android/docker.sh emulator    # the same for the emulator of a PC
tests/android/run.sh                 # tries it out there
adb install client/android/build/out/kiste-phone.apk
```

Without `KISTE_KEYSTORE` it is signed with a key that is made on your computer the first time. Android only replaces an app by one with the same key, so keep `~/.cache/kiste/android/home`.
`Live.kt` is where the news of the engine arrive, `Work.kt` keeps the app alive while it is at work and is the notification, `HomeWidget.kt` draws the widget.
