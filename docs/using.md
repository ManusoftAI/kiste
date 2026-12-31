# Using the Kiste

Installing it: [README](../README.md). This is what you can do once it runs.

## Box, app or iPhone

Whatever you ask with, the same server answers, and all share one conversation. `kiste connect` on its computer connects a new one.

- **The box:** this page describes it. [Setting it up](#setup-page).
- **The app** for Mac and Windows looks and works like the box: ask, dictate, meetings, kids mode, older conversations, and the same things to say, except those
  about the display, and the volume only on a Mac. What is different there, such as the keys and dictating into any program: [the app](../client/README.md).
- **An iPhone** asks with two shortcuts, see below. There is also an [app with a widget](../client/README.md#the-iphone), and one [for Android](../client/README.md#android), which you still have to build yourself.

What the server does is the same everywhere: a new conversation after a pause, your notes, the pronunciation, [its settings](server.md).

### iPhone

`kiste connect`, or `kiste phone` at once, shows a code: scan it, copy the connection, add a shortcut. "Kiste" records what you
say, "Kiste Text" dictates and works in noise. The page behind the code explains every tap. The answer
is read out sentence by sentence, like on the box. More: [iOS shortcuts](server.md#ios-shortcuts).

Start them the way you like:

| | |
|---|---|
| Siri | "Hey Siri, Kiste" |
| Action button | Settings → Action Button → Shortcut → Kiste |
| Tap on the back | Settings → Accessibility → Touch → Back Tap → Double Tap → Kiste |
| Home screen | in the Shortcuts app hold "Kiste", then Share → Add to Home Screen |
| Lock screen, Control Center | edit it, add the control "Shortcut", choose Kiste |

A shortcut cannot do everything: it does not keep a recording if the server is out of reach, and an answer you stop does not come back. Other
phones are not supported yet; [the protocol](protocol.md) is open for them.

Everything below is about the box, and mostly true for the app.

## Talk

| | |
|---|---|
| **Press shortly** | the recording goes on until you press again |
| **Hold** | it records as long as you hold, letting go sends it |

Both work with the **talk key** on the side and with the round button on the display, from every screen, also while the display is
off. Then the box stays dark and tells you everything by sound. Asleep, it wakes up with the same press and records at once.

Wait for the rising *pling*, then talk. The answer is read out sentence by sentence while the agent is still working, and stands on the display. A long one
scrolls along with the voice; if you scroll yourself, it stays where you are.

**Is there more to come?** The bar below the answer says so. A wave: it speaks. Three moving dots: the agent is still at work, wait for more. A filled button with the microphone: that was
all, your turn. While the display is off, three falling notes say the same. If you want to hear them with the display on, too, switch on **Sound at the end** under Settings → Sound; in the app for the computer
it is under Settings → Speaker.

- **Add or correct something** at any time, also while it thinks or reads: "only the children's rooms", "stop, not today". With Claude Code it reaches the agent while
  it is still working. You hear "Got it, I pass it on", and the agent takes it into account as soon as the step it is at is done. Other agents answer it when they are
  finished with the question before.
  An answer that was not finished yet comes before the new one. If you talk into an answer, reading stops, and the agent is told what you did not hear. If you only touched the key and said nothing, the answer goes on.
- **A new conversation** starts after 30 minutes, or when you say "New conversation" or "New topic", also right before a question.
- **Changed your mind?** The left key drops a recording.
- **Pause, sound off:** the two buttons next to the wave while it reads. With the sound off, answers are only shown.
- A recording takes up to 10 minutes with a memory card, 1 minute without.

## Things to say

These the server does by itself, at once and without the language model. The words that count have to be in it, the rest is up to you.

| | In English | In German |
|---|---|---|
| [Obey only you](server.md#whose-voice) | "Learn my voice" | "Lerne meine Stimme" |
| Stop learning | "Cancel" | "Abbrechen" |
| [Kids mode](server.md#kids-mode) | "Kids mode on", "Kids mode off", "Is the kids mode on?" | "Kindermodus an", "Kindermodus aus", "Ist der Kindermodus an?" |
| Forget the conversation | "New conversation" | "Neues Gespräch" |
| Record a meeting, on the box and in the app | "Start a meeting" | "Starte ein Meeting" |
| Open something on the box and in the app (the QR code only on the box) | "Open the meetings", "Open the dictations", "Open the settings", "Show me the QR code", "Go to the start screen" | "Öffne die Meetings", "Öffne die Diktate", "Öffne die Einstellungen", "Zeig mir den QR-Code", "Geh zum Startbildschirm" |
| Volume (also in the app on a Mac) and display of the box | "Louder", "Quieter", "Make the display brighter", "Make the display darker" | "Lauter", "Leiser", "Mach das Display heller", "Mach das Display dunkler" |
| [Dictate](../client/README.md#dictations), to the computer used last or to the one you name | "Dictate Dear Anna, …", "Dictate to Windows: Dear Anna, …" | "Diktiere Liebe Anna, …", "Diktiere auf Windows: Liebe Anna, …" |
| [Change what stands there](../client/README.md#changing-what-stands-there), while switched to **Dictate**: what is marked on the computer, or else the last dictation | "Shorter", "Not Tuesday, Wednesday", "Delete that", "Undo that" | "Kürzer", "Nicht Dienstag, Mittwoch", "Lösch das", "Mach das rückgängig" |
| Change to [another server](#the-screens), on the box and in the app | "Connect me to the Mac", "Switch to the office" | "Verbinde mich mit dem Mac", "Wechsle zur Firma" |

For another server say its name, the beginning of it, or where it is ("home", "work"). If it does not answer, you hear a *tock* and stay where you are. The server you are talking to learns the names of the others for this, not their addresses. Each of them has to know the command, so update them all, or the way back is only on the display.

The box does its part as soon as it has read out the short answer, and only for your voice. If you asked in the dark, the display goes on for it. A recording that had to wait for Wi-Fi starts nothing any more. If you say it differently, or want several things at once ("The display is too bright, and a bit quieter please"), the agent understands it and lets the box do it, which takes a few seconds longer. For that it has to be able to run commands, as `claude-code` can. A meeting is stopped by hand (hold the button on the display or the talk key for 2 seconds): while it is being recorded, the box does not listen to questions.

"Could you please learn my voice again?" and "My voice you must learn" are fine. Longer messages and questions about these things go to the agent. So does everything
else, for example ["Set up a second brain for me"](second-brain.md).

## Sounds

| You hear | It means |
|---|---|
| *pling*, rising | it records |
| *plong*, falling | recording finished |
| a short *tock* | too short, or dropped |
| gong | an answer comes, after a while in the dark, or [a meeting](#meetings) is written down |
| three falling notes | that was all of the answer. In the dark, or [always](#talk) |
| three rising notes | the box has started |
| four notes | an update is being loaded; four rising ones: it is installed |

## Keys

| | |
|---|---|
| **Talk key** (side) | talk, wake up. While a meeting is recorded: hold for 2 seconds to stop it |
| **Left key** (BOOT) | one step back; wake up |
| **PWR** | display on or off, also while it reads. Hold for 4 seconds: switch off. It also wakes the box from deep sleep, with the display on |

## The screens

The **start screen** has a switch for what becomes of what you say, the button for it, the list of what was before, and below the quota of your language model,
the apps and the settings. Press the left key to go back. [The app for the computer](../client/README.md) is laid out the same.

| Switch | The button and the talk key | The list |
|---|---|---|
| **Ask** | asks your agent | **Conversations:** what each was about. Tap one to read it, *Go on with it* continues it at once, also one you started on another device. The arrow beside a question reads its answer out again, see [below](#hear-an-answer-again) |
| **Ask**, tapped again: **Kids** | [kids mode](server.md#kids-mode), whoever speaks: patient answers, no access to your files. Needs a model for it on the server | the conversations of the children |
| **Dictate** | whatever you say becomes text, corrected, and is not answered | **Dictations** of the last 7 days from all your devices. Open one to insert it once more where the cursor is on your computer, or to delete it with two taps; the app for the computer can also copy it. With the app the text also appears [where the cursor is on your computer](../client/README.md#from-the-box), and with several computers a second tap on **Dictate** chooses which one, and the big button shows its name; if "Enter" is your very last word, the key is pressed there after it |
| **Meeting** | the button [records a meeting](#meetings), the talk key still asks | **Recordings** |

Swiping left and right changes the switch as well. It stays that way when the display goes dark and the box falls asleep. After 10 minutes without a word it is back at *Ask*, so that the key never does something unexpected hours later; the left key
takes you there at once. If somebody else spoke last, your conversations and dictations stay hidden until you have asked something yourself. If something is waiting or missing, it stands on the button for the list. At the top: date, WireGuard, Wi-Fi, battery. The clock follows the time zone of
the first server.

- **Quota** shows how much of your limits is used and when they start again, or the money spent. Tap it for details.
- **Apps** (the four squares) opens the page with the tiles, a swipe to the left behind *Meeting* does, too; apps of your own have theirs there.
  A swipe to the right or the left key leads back.
- **Server**, a tile among the apps, shows which one is in use and whether it answers, and switches between up to four, for example one at home and one at work. The conversation, waiting recordings and answers
  stay with the server they belong to. Updates always come from the first one.
- **Settings:** Wi-Fi, Server (the same list), Setup, Sound (volume, [sound at the end](#talk)), Display (brightness, [design](designs.md)), Battery, Storage, About. The box keeps what you set, also volume and
  brightness that you changed by voice, when it sleeps, restarts or gets an update.

After 20 seconds of rest the display shows a dark idle picture, also after an answer (muted, the text stays, so that you can read it). After a
minute it goes off and the box sleeps deeply. On the cable it takes twice as long. All three times can be changed under `[box]` in
`config/kiste.toml` on the computer, see [server.md](server.md#settings-of-the-box). While an answer is open it stays awake for up to 5 more minutes (up to 15 for many recordings from the way), but not without Wi-Fi. When the display goes off, the text of the last conversation is
gone from it, so that nobody else reads it.

### Hear an answer again

Open a conversation and tap the arrow beside the question. You hear the answer word for word as it was then: nobody is asked for it, so it costs no quota, and what it did then, like starting a meeting, it does
not do again. The left key leads back to the conversation. With the sound off it is only shown. Your next question belongs to the conversation that is going on, not to the old one; for that there is *Go on with it*.
Without an arrow the sound of that answer is no longer there.

## Without a connection

With a memory card nothing you say gets lost. The display says "Saved", the recording waits on the card, and goes out by itself as soon as the box is
awake and reaches the server. Within two minutes the answer is read out as usual. Later you hear a gong, and the answer waits on the
display until you tap it. The agent is told when you asked, so "in an hour" is understood correctly. Several recordings from the way get one
answer together, which says what each was about; what could not be understood is mentioned at its end. As that takes a while, the box tells you at
once: "25 recordings have arrived. I will get back to you in about 8 minutes." It learns from the last times how long your computer needs, and stays
awake until the answer is there, up to 15 minutes. The gong sounds as soon as the answer is known; the end of a long one is voiced while you listen to the beginning. If it takes longer, the answer comes when you next wake the box. Answers you have missed are read
out after waking up if they are younger than 6 hours.

**Ask something else meanwhile.** It is answered first, and on its own. The answer to the recordings from the way is still worked on, and comes after it: read out
right away if it is there already, otherwise with a gong. Afterwards both belong to the same conversation.
This works with every brain that comes with the Kiste. One of your own that keeps sessions has to [promise it](extend.md), otherwise the new question waits its turn.

To save battery, the box looks for a known Wi-Fi often only in the first minute, then every 20 to 60 seconds. Back home, switch the display on or
just talk: then it looks at once.

**On the way:** store the hotspot of your phone under Setup, with "Use WireGuard here", and load a WireGuard file for the box, step by step [below](#wireguard). Then it reaches
the server at home from everywhere. It only uses the tunnel for a server in your home network, and never sends token or recording to a
stranger's device that happens to have the same address.

## Meetings

The box records a conversation at a table, for hours if need be. The server turns it into a transcript with speakers and minutes, and you talk
about it like about anything else. You need a memory card in the box. For title and minutes by themselves: Claude Code or a model that can only talk, see
[the server](server.md#meetings).

**Ask everybody first.** In many countries, Germany among them, recording people without their consent is a crime. The box does not remind you.

**Record.** Tap **Meeting** at the top of the start screen, then the button. It records at once and until you stop it: hold the button or the talk key for 2 seconds, a ring on the display fills meanwhile. Put
the box in the middle of the table; who sits close and speaks one after the other is understood best. After 20 seconds only a red dot and the time are
left, after a minute the display goes off, any key shows it again. Meanwhile there are no questions and no gong. It works without Wi-Fi, starts with at least
10 % battery, and saves and ends by itself at 5 %.

**Wait for the gong.** When there is Wi-Fi, the recording goes to the server, which needs some minutes to write it down, for an hour about 10 to 20. When transcript, title and
minutes are there, the box sounds the gong, also if nobody spoke. Look at it, and that meeting is on the display. After a short meeting, up to about a quarter of an hour, the box stays
awake in the dark for up to two minutes, and the gong often comes within half a minute. Otherwise it sleeps and wakes up now and then without light to ask. Between 22:00 and 8:00 and with the sound off there is no gong: then you see it the next time you use the box. After several
hours, or with a battery below 15 %, it no longer wakes up by itself.

**Look.** *Recordings* below the button lists the ones of this box with their state: on the card, on its way, being written down, speakers open, written down.

**Talk about it.** Tap a recording, then **Talk about it**. It listens at once, tap the display when you are done. It is a conversation of its own and
answers only your voice, once the server [has learned it](server.md#whose-voice). It ends when you leave it with the left key, which leads back to the recording, or to the list if you have deleted it.

| You say | What happens |
|---|---|
| "What did we decide?", "Who wanted to call the plumber?" | it looks it up and says how sure it is |
| "Name the speakers" | it plays a few seconds of each voice and asks who that is. "Another one", "that is me", "the same as before" and "I do not know" work, too |
| "Speaker 2 is Anna" | the name is changed everywhere |
| "File it with my notes", "Mail me the minutes" | whatever your agent can reach. A model that can only talk cannot do this |
| "Call it Budget 2027" | another title |
| "Delete it" | it asks once, then recording, transcript and minutes are gone, on the server and on the card |

**What is kept.** The card is cleared as soon as everything is written down. The server deletes the sound after 7 days, so name the speakers before that. Transcript
and minutes stay until you delete them. If nobody spoke, all of it goes after 7 days. Voiceprints of the others are never stored.

**What it cannot do.** It hears from a distance: words can be wrong, and so can who said them, above all when people talk at the same time. Two similar voices may
become one, which cannot be separated afterwards. Read the minutes before you rely on them.

## Setup page

With a cable the computer does it: `kiste box` puts on the firmware, the box opens this page by itself, and gets Wi-Fi, server and language.
The server gets the place you chose in `kiste setup`: home, work, a data centre. What it had stored stays. For the settings alone tap Settings, then Setup, leave the page open, and run `kiste box --settings`. If the box knows
another server already, this one is added; tap Apps and then Server on the start screen to choose it.

**The server runs on another computer than the one with the cable?** Install it there first and run `kiste connect wifi`: it shows one line with address and token. Then, on the computer
with the cable: `kiste box --server "http://192.168.1.20:10041#…"`, with that line. It tries both, and gives them to the box instead of its own. With the address alone it asks for the token. This also works
together with `--erase` and `--settings`. The computer with the cable needs an installed Kiste as well, but its server does not have to run.

**Like new,** to give the box away or to see what a new user sees: `kiste box --erase` copies what is stored on the box to `data/box-stored.bin` on the
computer, erases the box, and sets it up again. Until the firmware is on, the display stays dark or keeps its last picture. `kiste box --restore` puts
the copy back: Wi-Fi, servers, WireGuard, everything. The copy holds passwords and keys in plain text, so keep it to yourself; after restoring you are asked
whether it can go. An existing copy is never overwritten. The memory card is not touched, so take it out before you give the box away.

Without a cable, `kiste connect wifi` shows the line for the server:

Settings → Setup opens a page for your phone: scan the code, or join the Wi-Fi shown on the display. You can also open it in the Wi-Fi you
are in, with a six-digit code from the display. It closes after 10 minutes without use.

- up to 20 Wi-Fi networks. "Home" is preferred over others
- up to four servers with a connection test: paste the whole line as the address, the token then goes to its place, and where they are: the box shows a symbol, and with "At work" it always says whom you are talking to
- WireGuard from a `.conf` file. Every box needs an access of its own
- the language of the screens. The voice speaks the language of the server

### WireGuard

1. Let your router or WireGuard server make a new access, only for this box, and save its `.conf` file.
2. Box: Settings → Setup. Open the page: scan the code with the phone, or open the address in a browser and type in the six digits.
3. **Wi-Fi:** add the hotspot of your phone, tick **Use WireGuard here**. An iPhone needs "Maximize Compatibility" under Personal Hotspot, because the
   box only knows 2.4 GHz.
4. **WireGuard:** choose the file, or paste what is in it. Save.
5. Try it away from your own Wi-Fi: with the hotspot on, ask something.

## Battery

At 15 % the box says once that it is almost empty. It charges slowly on purpose, that is good for the small battery. It can stay on the cable.

## Memory card

Any microSD card with FAT32. It holds `kiste/queue` (recordings that wait), `kiste/designs` (your designs) and logs, never passwords. Under Settings →
Storage you can test it, remove it safely, or use the box as a USB card reader. While it is a card reader you cannot talk to it.

## Updates

The box asks its first server for a new firmware, loads it when nobody is using it, and restarts. A version that does not start is
replaced by the one before. Settings → About shows which one is running.

On the computer, `kiste version` says which one the server is, and `kiste update` gets the newest one, for the box as well. If your
Kiste did not come from Git, it cannot update itself: `kiste update` then shows the few commands that change that once and for all. Your settings,
conversations and models move with it.

## On the computer and on the phone

- `./voice-resume` opens the current conversation in the terminal, in Claude Code or Codex, with everything you have said.
- [The app](../client/README.md) for Mac and Windows, and two [shortcuts for the iPhone](#iphone).
- **A word sounds wrong?** Tell the Kiste: "You say Zoe wrong, it is Zo-ee." With Claude Code or Codex it adds the word itself. Or write `ZOE = Zoey` into
  `config/pronunciation.txt`. Both count from the next answer on.
- **It keeps hearing a word wrong?** Tell it: "You always hear repita, I mean repeater." With Claude Code or Codex it adds the word itself. Or write
  the word into `config/words.txt`, one per line, see [words it should know](server.md#words-it-should-know).
- **It should always do something in a certain way?** Tell it as well: "From now on keep your answers shorter." It writes that into your
  [own instructions](server.md#your-own-instructions).
- [A second brain](second-brain.md): notes you make and find by voice.
- [Only your voice, and a kids mode](server.md#whose-voice) for everybody else.

## When something is wrong

On the computer, `kiste doctor` looks at every part and says what to do.

| | |
|---|---|
| Nothing happens at all | It sleeps: press the talk key. Still nothing: charge it for ten minutes, then hold PWR for 4 seconds and switch it on again |
| "No Wi-Fi" | Settings → Wi-Fi. The box only knows 2.4 GHz |
| "Server not reachable" | Settings → Setup, "Test the connection" says what is missing. On the computer: `kiste doctor`. A Mac has to allow incoming connections for Python, and must not sleep: `kiste setup` asks about that. On Linux a firewall may block port 10041 |
| It worked on Windows and now it does not | The server only runs while you are logged in, and not while the computer sleeps. "Server not reachable" from the beginning: `kiste setup` opens the firewall |
| It only fails with a name ending in `.local` | Enter the IP address of the computer instead, and let your router always give it the same |
| "The server answers, but the token is wrong" | `kiste connect` on the server shows address and token in one line, paste it as the address |
| Answers take long | The log of the server (`kiste logs`) has a line `done` with the seconds for every step: `stt` hearing, `claude` thinking, `tts` speaking. If all are small, it is the Wi-Fi: Settings → Wi-Fi shows the signal, `data/box-log` on the server has the log of the box and a ping history |
| It does not know my voice | Say a full sentence, not one word. If that does not help, learn again: [whose voice?](server.md#whose-voice) |
| "The quota is used up" | The limit of your language model. The start screen shows when it starts again |
| An answer stops after ten minutes | That is the limit for one question: `timeout` in `config/kiste.toml` |
| After an update something is odd | `curl http://<address of the box>/info` says which version runs and why the box restarted last. Please [tell us](../CONTRIBUTING.md) |
