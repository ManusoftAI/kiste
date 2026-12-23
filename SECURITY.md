# Security

Found a hole? Please do not open an issue. Report it with **Security → Report a vulnerability** on GitHub.

## What protects you, and what does not

- **The token is the key to everything.** Whoever has it can ask the agent, and with `claude-code` or `codex` the agent acts on the
  computer with your rights. To change it: new `KISTE_TOKEN` in `.env`, restart, enter it on the box and in the shortcuts.
- **No encryption of its own.** Server and box speak plain HTTP. In your home Wi-Fi others in the same network could listen in,
  token included. On the way use WireGuard, it is built into the box. Never open the port to the internet.
- **Server names ending in `.local`** are asked for in the Wi-Fi the box is in, without the tunnel, so that a laptop works on the hotspot of your
  phone. In a Wi-Fi with strangers one of them could answer to that name and get token and recording. Enter the IP address instead if you go there.
- **Firmware updates** come from your own server, are checked for transmission errors but not signed. Who controls the server or the
  network between them controls the box.
- **The box in the wrong hands:** tokens, Wi-Fi passwords and the WireGuard key are stored in its flash without encryption, recordings
  and logs on the memory card. If it gets lost, change the token and remove its WireGuard peer.
- **The voice check** is a convenience. A recording of your voice gets through.
- **Asking before deleting or sending** is an instruction for the model, not a lock. Limit what the agent can reach.
- **What a page or file says** can influence an agent that reads it. That is true for every agent with tools.
- **The kids mode** runs in a container without your files and without your accounts, except for the token of the language model.
- **Extensions** run with all rights of the server.
- `GET /health` on the server and `GET /info` on the box (version, address, state) answer without a token.

## Where your words go

Recordings, texts and answers stay on the server in `data/` until you delete them. The text of a question goes to the language model
you have chosen, the recording does not leave the server.
