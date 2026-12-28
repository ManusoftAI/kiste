// Every language has the same keys, tests/page/client.mjs looks after that. The same words as on the box where it has them.
const TEXTS = {
  en: {
    ready: "Ready", readyHint: "Hold the key to talk\nor press it shortly", listening: "Listening", latched: "Press shortly to send", held: "Release to send",
    sending: "Sending …", thinking: "Thinking …", thinkingHint: "Press: ask something else", speakingHint: "Press to interrupt",
    doneHint: "Press the key for the next question", newHint: "The next question starts a new conversation",
    again: "Try again", error: "That did not work",
    errors: {
      setup: "Not connected yet\nOpen the settings and paste the connection",
      unreachable: "The server does not answer\nIs this computer in its network?",
      token: "The server does not know this token\nPaste the connection again in the settings",
      refused: "The server refused that", link: "This is not a connection. It looks like http://…/phone#…",
      microphone: "No microphone\nChoose another one in the settings",
      silent: "The microphone stays silent\nMay the Kiste use it? See the privacy settings of the system, then ask again",
      speaker: "No sound\nChoose another speaker in the settings",
    },
    settings: "Settings", server: "Kiste Server", none: "Not connected", paste: "Paste the connection here", connect: "Connect", connected: "Connected",
    connectHint: "On the server:  kiste phone  shows it, http://…/phone#…",
    microphone: "Microphone", speaker: "Speaker", system: "As the system", key: "Key that works everywhere", press: "Press the new keys", taken: "These keys are taken",
    autostart: "Start with the computer", open: "Open", fresh: "New conversation", quit: "Quit",
  },
  de: {
    ready: "Bereit", readyHint: "Taste halten zum Sprechen\noder kurz drücken", listening: "Ich höre zu", latched: "Kurz drücken zum Senden", held: "Loslassen zum Senden",
    sending: "Sende …", thinking: "Denke nach …", thinkingHint: "Drücken: noch etwas fragen", speakingHint: "Drücken unterbricht",
    doneHint: "Taste für die nächste Frage", newHint: "Die nächste Frage beginnt ein neues Gespräch",
    again: "Noch einmal senden", error: "Das hat nicht geklappt",
    errors: {
      setup: "Noch nicht verbunden\nÖffne die Einstellungen und füge die Verbindung ein",
      unreachable: "Der Server antwortet nicht\nIst dieser Computer in seinem Netz?",
      token: "Der Server kennt dieses Token nicht\nFüge die Verbindung in den Einstellungen neu ein",
      refused: "Der Server hat das abgelehnt", link: "Das ist keine Verbindung. Sie sieht aus wie http://…/phone#…",
      microphone: "Kein Mikrofon\nWähle in den Einstellungen ein anderes",
      silent: "Das Mikrofon bleibt stumm\nDarf die Kiste es benutzen? Sieh in den Datenschutz-Einstellungen des Systems nach und frag noch einmal",
      speaker: "Kein Ton\nWähle in den Einstellungen einen anderen Lautsprecher",
    },
    settings: "Einstellungen", server: "Kiste Server", none: "Nicht verbunden", paste: "Verbindung hier einfügen", connect: "Verbinden", connected: "Verbunden",
    connectHint: "Auf dem Server zeigt  kiste phone  sie an, http://…/phone#…",
    microphone: "Mikrofon", speaker: "Lautsprecher", system: "Wie das System", key: "Taste, die überall geht", press: "Drücke die neuen Tasten", taken: "Diese Tasten sind schon belegt",
    autostart: "Mit dem Computer starten", open: "Öffnen", fresh: "Neues Gespräch", quit: "Beenden",
  },
};
const L = TEXTS[navigator.language.slice(0, 2)] || TEXTS.en;
