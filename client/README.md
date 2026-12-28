# The app for the computer

A small window that does what the box does: talk to your server, hear and read the answer. And it writes for you: **dictate into any program.**
So far for the Mac only, and you build it yourself. Windows and Linux compile the same code, but dictation does not insert anything there yet.

## Use

The start looks like that of the box: the button to talk, below it the quota of your language model, the server in use and the settings. A click on the quota
shows it as the box does, another click asks again. The arrow or Escape leads back from an answer.

- Paste the connection that `kiste phone` shows on the server: `http://…/phone#…`. Several servers are possible, one is in use.
- **Talk: ⌃ ⌥ K.** Hold it, or press it shortly to start and once more to send. Works in every program.
- **Dictate: ⌃ ⌥ D.** The same, but what you say appears where the cursor is. The server recognises it and lets the brain correct what was misheard,
  punctuation and "uh"; that takes a few seconds. If the brain is too slow or changes too much, you get what was heard. Without correction: Settings → Keys.
- Both keys can be changed under Settings → Keys.

Dictation never presses Enter. If you have changed to another program meanwhile, or the cursor is in a field for a password, nothing is inserted: the text is
in the clipboard and in the window. Otherwise the clipboard is afterwards what it was before. The server keeps neither the recording nor the text.

macOS asks twice, for the microphone and, with the first dictation, under Privacy & Security → Accessibility. It forgets both whenever you build the app
again, because it is not signed with a certificate: remove the old entry there with "−", then allow it once more. Signed with one of your own
(`codesign --force --sign <certificate> --preserve-metadata=entitlements,flags,identifier Kiste.app`), it remembers.

The server needs `POST /api/dictate`, see [the protocol](../docs/protocol.md). An older one still talks, but cannot take dictation.

## Build

Rust and `cargo install tauri-cli`, then in `client/desktop`: `cargo tauri build`. The app is in `client/target/release/bundle/macos`.

| | |
|---|---|
| `core` | everything without a window: server, sound, order of the answers, dictation. `cargo test -p kiste-core` |
| `desktop/src` | window, menu bar, keys, `paste.rs` inserts the text |
| `desktop/ui` | what the window shows, `tests/page/client.mjs` tries it out |
