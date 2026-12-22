# A second brain, set up by voice

Tell the Kiste what you want to keep, and ask for it months later: when the boiler was serviced, what Anna wishes for her birthday,
what is still open on the garden shed. The notes are plain text files in a folder on your computer. You never have to look at
them, but you can, with any editor.

## Set it up

You need `claude-code` or `codex` as [brain](../README.md#what-you-need); `openai-compatible` only talks and cannot keep files.
With `codex` first create an empty folder and set, under `[codex]` in `config/kiste.toml`, `folder` to it and
`sandbox = "workspace-write"`, otherwise it may not write.

Then press the button and say:

> **"Set up a second brain for me."**

It asks you about five short questions, one at a time, and creates everything. You can stop at any point and say "go on with my
second brain" later. If you already have a folder with notes, for example an Obsidian vault, say so: it is used as it is.

## Use it

| You say | It does |
|---|---|
| "Remember that the boiler was serviced today, 140 dollars." | files it where it belongs, with the date |
| "When was the boiler serviced?" | looks it up, and says so if there is nothing |
| "I have to call the tax office by Friday." | a task with a date |
| "What is still open?" | reads you the tasks, the urgent ones first |
| "What do you know about the garden shed?" | sums up the note |
| "Take that back." | undoes the last change |
| "Tidy up the inbox." | sorts what it was not sure about, together with you |

Names are hard for a speech recognition. The second brain keeps a list of yours with their spelling, so that "Shawn" becomes the
Sean you know. If one is wrong, say it once: "Sean is spelled S, E, A, N."

It does not remind you by itself, the Kiste only speaks when it is asked. If your agent can reach your calendar, ask it to put
appointments there.

## Who can hear it

- **Everybody who can press the button** can ask for your notes, until you say "Learn my voice", see [voice check](server.md#whose-voice).
- What the agent reads goes to the language model you have chosen, only the files it opens for an answer. The rest stays with you.
- Passwords, PINs and card numbers do not belong in there, and the agent is told not to write them down.
- The folder belongs in your backup. Nothing is uploaded unless you ask for it.

## Without voice

Copy [`docs/second-brain`](second-brain) to a place of your choice, replace `{name}` in `AGENTS.md`, set `folder` in
`config/kiste.toml` to it and restart the server.

---

# For the agent

You have been asked to set up a second brain, probably by voice. Read this part to the end before you ask or create anything.

**How to talk.** One question at a time, each short enough to be answered in one sentence. No file names, no lists. Take what you
get: a short answer is fine, "I do not know" as well. Speak the language of the user, and write all files in it, also the
templates.

**1. Look first.** Is there a `SETUP.md` in the notes folder, or in `~/second-brain`? Then go on where it stopped. Otherwise look at the
folder you are working in:

| You are in | The notes go to |
|---|---|
| a folder with notes, or an empty one | here |
| the home folder | `~/second-brain`, new |
| anything else, such as a software project | ask: a new folder `~/second-brain`? |

If there already is an `AGENTS.md` or `CLAUDE.md` or a second brain, change nothing in it without asking; offer to add what is missing.

**2. Ask,** about these five things. After every answer write it to `SETUP.md` in the notes folder at once: the conversation may
break off, and it ends after half an hour of silence.

1. What should it help with most: home and family, work, a hobby, health?
2. Which people come up often? First names and who they are. Ask for the spelling only if a name is unusual.
3. What is on their mind right now, two or three projects or plans?
4. Is there something that must never be written down?
5. Are there notes already, and where?

**3. Say in two sentences what you are going to create, and wait for a yes.**

**4. Create it.** Copy the files from [`second-brain`](second-brain) next to this guide and translate them if needed. Replace `{name}`. Then:

- `names.md`: the people from question 2, with who they are
- `projects/<name>.md`: one file for each project from question 3, with what you have heard and nothing else
- `AGENTS.md`: what must never be written down (question 4) goes under "Never"
- `INDEX.md`: every file you created, and the notes that were there before, by topic
- do not move or rename existing notes
- if Git is installed: `git init`. If `git config user.email` prints nothing, give this folder a name of its own, otherwise nothing can be
  committed: `git config user.name "Second brain"` and `git config user.email second-brain@localhost`. Then commit everything. Never add a remote
- delete `SETUP.md`, it has done its job

**5. Make sure you find it next time.** Are the notes in the folder you are working in? Then skip this step and ask nothing about folders: you
start there every time. If they are somewhere else, ask whether you may work there from now on, because that changes what you see first.

- **Yes:** set `folder` in `config/kiste.toml` of the Kiste to it, in the table of your program (`[claude_code]` or `[codex]`), and run
  `uv run python -m kiste restart` in the folder of the Kiste. It restarts after your answer, and a new conversation begins. So do step 6 in the
  same answer.
- **No:** add one line to the `CLAUDE.md` or `AGENTS.md` of the folder you work in: where the second brain is, and that its `AGENTS.md` applies.

**6. Let them try it.** For example: "Try it: say, remember that the passport runs out next May. And tomorrow ask me when it runs out." If the
voice check is off, add once that everybody who can press the button can ask for the notes, and that it only takes the words "Learn my voice" (in German
"Lerne meine Stimme") and five sentences to change that.

Do not offer more than this on the first day. What is missing shows by itself.
