# Dictating into a program: targets

A target says what is special about writing into one program: how it is recognised, what the text should look like there, and which keys it needs.
It is **one text file, no code**. Without one, dictating works in every program that can paste, so you only need a target if something is not right yet.

You need not write it yourself. Tell your coding agent, in the folder of the Kiste:

> Read docs/targets.md and make dictating work in nano.

- [Step by step](#step-by-step), also for agents
- [Example: nano](#example-nano)
- [All keys](#all-keys)
- [How a program is recognised](#how-a-program-is-recognised)
- [What the app does with marked text and with the last dictation](#marked-text-and-the-last-dictation)
- [If it does not work](#if-it-does-not-work)
- [Sharing it](#sharing-it)

## Step by step

1. **Look whether there is one already:** the built-in ones are in [`kiste/targets/`](../kiste/targets). A file of your own with the same name replaces a built-in one.
2. **Find out what the program is called** on the computer you dictate on. That may be another computer than the one of the server. Dictate one sentence into the
   program, then look in the app under Settings → About → Last dictation: it shows the program, the title of the window and the target that was used.
   Agents that cannot see the app ask the user for these, or on that computer:

   ```bash
   osascript -e 'id of app "Slack"'                      # Mac: the name of a program
   ```

   ```powershell
   Get-Process | Where-Object MainWindowTitle | Select-Object ProcessName, MainWindowTitle     # Windows: names and titles, add .exe to the name
   ```
3. **Write `extensions/targets/<name>.toml`** in the folder of the server. The name of the file has only a-z, 0-9, `-` and `_`. Start with as little as possible.
   `extensions/` survives updates.
4. **Check it.** This reads the file, shows what the app will do, and tries every `[[test]]` with your own model. Each test is one short request:

   ```bash
   uv run --env-file .env python -m kiste.check target <name>
   ```
5. **Try it out.** It counts from the next dictation on, without a restart. The log of the server says `into <name>` at the end of the line about the dictation.
   What only the real program can show, such as whether its keys do what they should, has to be tried there.

## Example: nano

nano is a text editor inside a terminal. So it is based on the built-in target `terminal`, and only the title of the window tells it apart:

```toml
# extensions/targets/nano.toml
name = "the text editor nano"      # the model reads this: "The text goes into the text editor nano."
based_on = "terminal"              # everything from there, and what stands here on top

[match]
title = "nano"                     # a word in the title of the window

[behavior]
one_line = false                   # in the terminal itself a new line would run the command, here it is only a new line

[[test]]
say = "Erste Zeile, neue Zeile, zweite Zeile"
expect = "Erste Zeile\nZweite Zeile"
```

The Terminal of the Mac puts the running program into the title by itself. Others show what the shell tells them, and through `ssh` only the shell on the other
side knows. If the title does not say `nano`, this makes it, in `~/.bashrc` or `~/.zshrc` on the computer where nano runs:

```bash
nano() { printf '\033]0;nano %s\007' "$*"; command nano "$@"; printf '\033]0;\007'; }
```

A page in the browser works the same way: `based_on = "browser"` and a word from its title. If the page is a terminal, `based_on = "terminal"`, a word from the title, and the browsers in `mac` and `windows`, copied from `kiste/targets/browser.toml`: nothing can be marked with the keys there. On Windows such a page needs `[behavior.windows]` with `paste = "ctrl+shift+v"`, because Ctrl+V belongs to the shell. A program with a window of its own needs `mac` and `windows` instead of
`title`, as in [`slack.toml`](../kiste/targets/slack.toml).

## All keys

Everything may be left out, except that `[match]` needs something. A key that does not exist is an error, not silently ignored.

| Key | |
|---|---|
| `name` | what the model reads: "The text goes into …". Without it, the name of the file |
| `based_on` | another target, without `.toml`. Its programs, title and behavior count unless you set them again, its instructions come first |

**`[match]`**, how it is recognised. Each is a text or a list of texts, one of them is enough:

| Key | |
|---|---|
| `mac` | the bundle identifier, such as `com.tinyspeck.slackmacgap` |
| `windows` | the file of the program, such as `slack.exe`. Capitals do not matter |
| `linux` | kept for later, there is no app for Linux yet that can insert |
| `title` | whole words that stand in the title of the window; capitals do not matter. If there is a program as well, both have to fit |

**`[write]`**, what the model does with the words:

| Key | |
|---|---|
| `instructions` | what counts in this program, in English, as short as possible. The model already corrects what was heard wrong and turns spoken signs into signs. It reads this with every dictation there, so every sentence costs a little time and tokens |
| `rewrite` | `true`: the model may use other words than those that were said, for example because everything there has to be English. Without it, a text that is too different from what was said is thrown away |

**`[behavior]`**, what the app does on the computer. `[behavior.mac]` and `[behavior.windows]` have the same keys and count only there:

| Key | Without it | |
|---|---|---|
| `insert` | `"paste"` | `"type"`: character by character, for programs that cannot paste, such as some remote desktops |
| `paste` | `"cmd+v"`, `"ctrl+v"` | the keys that paste. PuTTY: `"shift+insert"` |
| `copy` | `"cmd+c"`, `"ctrl+insert"` | the keys that copy. Not `ctrl+c` where a terminal may be: with nothing marked it stops the running program |
| `enter` | `"enter"` | what is pressed if "Enter" is said at the end of a dictation |
| `before`, `after` | nothing | keys that are pressed before and after a new text, as a list: `["escape", "i"]` |
| `space_after` | `true` | a space after the text, so that the next dictation does not stick to it |
| `one_line` | `false` | new lines become spaces |
| `selection` | `"auto"` | how the app finds out what is marked: `"accessibility"` asks the system, `"copy"` presses the keys that copy, `"auto"` asks first and then copies, `"none"`: nothing can be marked and replaced there |
| `copies_line` | `false` | with nothing marked the program copies the whole line, as editors for code do |
| `replace` | `"select"` | how the last dictation is changed: `"select"` marks it backwards with Shift and the left arrow, `"backspace"` deletes it, see below, `"none"`: not at all |

Keys are written like `"ctrl+shift+v"`: `ctrl`, `shift`, `alt`, `cmd` (on Windows the Windows key) and at the end a letter, a digit, `enter`, `backspace`, `delete`, `insert`, `escape`,
`tab`, `space`, `left`, `right`, `up`, `down`, `home` or `end`.

**`[[test]]`**, as many as you like, for the model. They are also the best explanation of what you want:

| Key | |
|---|---|
| `say` | what is said, as the speech recognition writes it |
| `marked` | this text is marked meanwhile |
| `before` | or this was dictated last |
| `expect` | has to be in the text that comes out, one text or several |
| `never` | must not be in it |
| `change` | what it has to be: `""` a new text, `"change"`, `"delete"` or `"undo"` |

**For all programs at once:** a file called `general.toml`, or `mac.toml` and `windows.toml` for one system. They have no `[match]`. Their instructions come before those
of the target. This is the place for "Always write numbers as digits".

## How a program is recognised

The app fetches the list from the server with every dictation and compares it with the program in front, on the computer itself. **The title of a window
never leaves that computer**, the server only learns the name of the target. Targets with a `title` are tried first, then those with only a program, your own before
the built-in ones. If nothing fits, only `general.toml` and the one for the system count.

## Marked text and the last dictation

- **Something is marked:** whatever you say is about it, and the result takes its place. For that the marked text goes to the model that corrects your dictations.
- **Nothing is marked:** the text goes to the model together with your last dictation, if you are still in the same program. It decides whether you go on or want
  the last one changed, deleted or taken back; in doubt it is new text.
- **Nothing is replaced unseen.** Before that the app reads the place again. If the text there is not exactly the one it is about, it leaves everything as it is and puts the new
  version into the clipboard.
- **With `replace = "backspace"`** it cannot look. So it only does it if nobody has pressed a key or a button of the mouse since (on Windows not even moved it), which means dictating with the box, and only for one
  line of at most 500 characters.
- `change = false` under `[dictation]` in `config/kiste.toml` switches all of this off: then everything is written down.

## If it does not work

| | |
|---|---|
| the target is not used | the log of the server names files with mistakes. Compare the title under Settings → About with your `title`: whole words count, `nano` does not fit `nanotech` |
| nothing is inserted, but copied | the program does not come to the front, runs as administrator (Windows), or the cursor is in a field for a password |
| the text appears twice or in pieces | `insert = "type"`, or other keys for `paste` |
| what is marked is not noticed | `selection = "copy"`, or other keys for `copy` |
| the last dictation is not changed | the program changes what is pasted, for example by indenting it. Mark it, then it works |
| the model does not do what the instructions say | one clear sentence with an example in it works better than three. Write a `[[test]]` and change the sentence until it holds |

Something a file cannot say, such as a new system, is code: `Hands` in [`client/core/src/hands.rs`](../client/core/src/hands.rs) is all a system has to be able to do.

## Sharing it

A target that others can use belongs in `kiste/targets/`. Please send a pull request with this one file: with at least one `[[test]]` if it has instructions, without names or texts of
your own, and with a line that says on which system you have tried it. `tests/server/test_targets.py` checks the file by itself.
