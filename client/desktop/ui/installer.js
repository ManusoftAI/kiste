// Sets up the server on this computer. The questions come from kiste/setup.py, one at a time, and look like the settings here.
// They are in English there; GERMAN has them all, tests/server/test_static.py looks after that. What is missing stays English.
const GERMAN = {
  "Getting the Kiste": "Hole die Kiste", "The Kiste here is an older one, it gets the update": "Hier ist schon eine ältere Kiste, sie wird aktualisiert", "Git, it gets the Kiste and later its updates": "Git, es holt die Kiste und später ihre Updates",
  "uv, it gets Python and the packages": "uv, es holt Python und die Pakete", "Python and packages, this can take a few minutes": "Python und Pakete, das kann ein paar Minuten dauern",
  "Python and packages": "Python und Pakete, das kann ein paar Minuten dauern",
  "Looking who is there to answer": "Sehe nach, wer antworten kann", "Voice": "Stimme", "The natural voice, up to 1.5 GB": "Die natürliche Stimme, bis zu 1,5 GB",
  "Speech recognition": "Spracherkennung", "Starting": "Starte", "Waiting for the server": "Warte auf den Server", "Trying it out": "Eine Probefrage", "App": "App", 
  "Which language do you speak with it?": "Welche Sprache sprichst du mit ihr?", "How should it call you?": "Wie soll sie dich nennen?",
  "Where is this computer?": "Wo steht dieser Computer?", "At home": "Zuhause", "At work": "Bei der Arbeit", "In a data centre": "Im Rechenzentrum", "Somewhere else": "Woanders",
  "the box then always says whom you are talking to": "die Kiste zeigt es dann immer an",
  "Who answers?": "Wer antwortet?", "as it is now": "wie bisher", "ready": "bereit", "found, you still have to log in": "gefunden, du musst dich noch anmelden",
  "In which folder does it work?": "In welchem Ordner arbeitet es?",
  "If you have notes or a second brain already, take that folder. If not, a new one is fine": "Hast du schon Notizen oder ein Second Brain, nimm diesen Ordner. Wenn nicht, passt ein neuer",
  "May it change files in this folder?": "Darf es Dateien in diesem Ordner ändern?", "Without that it only reads": "Sonst liest es nur",
  "Address of the interface": "Adresse der Schnittstelle", "Key (stays in .env, is not shown)": "Schlüssel (bleibt auf diesem Computer)", "Which model?": "Welches Modell?",
  "Which voice?": "Welche Stimme?", "Natural (Pocket TTS)": "Natürlich", "wants a computer with four cores": "braucht vier Prozessorkerne", "Small (Piper)": "Klein", "also fast on a weak computer": "auch auf schwachen Computern schnell",
  "Start it together with the computer?": "Mit dem Computer starten?",
  "Keep the computer awake while it is plugged in?": "Den Computer am Netzteil wach halten?", "Keep the Mac awake while it is plugged in?": "Den Mac am Netzteil wach halten?",
  "Asleep, it cannot answer the box": "Im Schlaf kann er der Kiste nicht antworten",
  "May the box and your phone reach this computer?": "Dürfen die Kiste und dein Handy diesen Computer erreichen?",
  "Then please say yes when Windows asks right after this. It only opens the firewall for devices in your own network": "Dann sag bitte Ja, wenn Windows gleich danach fragt. Das öffnet die Firewall nur für Geräte in deinem eigenen Netz",
  "Take it anyway?": "Trotzdem nehmen?",
};
// What has something in it, and why something does not work
const PHRASES = [
  [/gets installed now/, "wird jetzt installiert"], [/needs an account with (.+)/, "braucht ein Konto bei $1"], [/only talks, no files and no tools/, "redet nur, ohne Dateien und Werkzeuge"],
  [/^(.+) on this computer$/, "$1 auf diesem Computer"], [/ or another address$/, " oder eine andere Adresse"],
  [/^It has to begin with (\S+) or (\S+)/, "Sie muss mit $1 oder $2 beginnen"], [/^It wants a key/, "Hier braucht es einen Schlüssel"], [/^A model is needed/, "Es braucht ein Modell"],
  [/^(\S+) does not list any models\. Does it run.*/, "$1 nennt keine Modelle. Läuft es dort, und stimmt der Schlüssel?"], [/^there is no model '(.+)', but for example (.+)/, "Ein Modell „$1“ gibt es nicht, aber zum Beispiel $2"],
  [/^(.+) is a file, not a folder/, "$1 ist eine Datei, kein Ordner"], [/^There is no (.+), and you may not create it/, "$1 gibt es nicht, und du darfst es nicht anlegen"], [/^You may not write in (.+)/, "In $1 darfst du nicht schreiben"],
  [/^Please make room first: this needs (.+)/, "Mach bitte zuerst Platz, es braucht $1"], [/^The server does not answer\..*/, "Der Server antwortet nicht. Versuch es noch einmal"],
  [/^Another Kiste server with another token is running on port (\d+)[^]*/, "Auf diesem Computer läuft schon ein anderer Server der Kiste (Port $1). Beende ihn zuerst"],
  [/^the download of (.+) is damaged, please try again/i, "$1 kam beschädigt an, bitte versuch es noch einmal"], [/^(.+) or newer is needed/, "Es braucht $1 oder neuer"],
  [/^(.+) already holds something else.*/, "In $1 liegt schon etwas anderes"], [/^(.+) did not work, see above\..*/, "Das ging schief: $1. Versuch es noch einmal, es geht dort weiter, wo es aufgehört hat"],
  [/^(.+) holds an older Kiste, and its update did not work.*/, "In $1 liegt eine ältere Kiste, die sich nicht aktualisieren ließ. Im Terminal: kiste update"],
  [/^(\S+) failed\./, "$1 ist fehlgeschlagen."], [/Run kiste setup again, it goes on where it stopped/, "Versuch es noch einmal, es geht dort weiter, wo es aufgehört hat"],
  [/^so far this only works on a computer with a processor of Intel or AMD/, "Das geht bisher nur auf einem Computer mit Prozessor von Intel oder AMD"],
];
const LOGIN = "Log in to ";   // and then the name of the agent
let step = null;   // the last line from the setup

function heard_as(text) {
  if (!text || document.documentElement.lang !== "de") return text || "";
  if (text.startsWith(LOGIN)) return `Bei ${text.slice(LOGIN.length)} anmelden`;
  if (text.startsWith("Getting the Kiste into")) return GERMAN["Getting the Kiste"];
  return GERMAN[text] || PHRASES.reduce((t, [what, german]) => t.replace(what, german), text);
}

const answer = value => { step = {busy: ""}; installer(); invoke("install_answer", {answer: value}); };

function installer() {
  const s = step || {}, T = heard_as, out = [];
  const back = () => { page = null; go(servers.length ? choose : home); };
  if (!step) {
    out.push(line("note", L.installWhat), el("div", {className: "pair"}, button(L.installHave, () => go(edit)), button(L.installGo, () => { step = {busy: ""}; installer(); invoke("install", {lang: document.documentElement.lang}); }, true)));
  } else if (s.done) {
    out.push(line("big wait", L.installDone), line("note", L.installDoneHint), el("div", {className: "pair"}, button(L.installTalk, () => { step = null; close(); }, true)));
  } else if ("wrong" in s && !s.ask) {
    out.push(line("name", L.error), line("note bad", T(s.wrong)), el("div", {className: "pair"}, button(L.installAgain, () => { step = null; installer(); }, true)));
  } else if (s.ask) {
    out.push(line("name", T(s.question)));
    if (s.more) out.push(line("note", T(s.more)));
    if (s.wrong) out.push(line("note bad", T(s.wrong)));
    if (s.ask === "choice") {
      out.push(...s.options.map((o, i) => {
        const e = item(T(o.label), {detail: o.more && line("detail", T(o.more)), on: i === s.at, onclick: () => answer(i)});
        if (i === s.at) e.append(symbol("ok"));
        return e;
      }));
    } else if (s.ask === "on") {
      out.push(el("div", {className: "pair"}, button(L.no, () => answer(false), !s.default), button(L.yes, () => answer(true), s.default)));
    } else {
      const input = el("input", {type: s.ask === "secret" ? "password" : "text", autocomplete: "off", spellcheck: false, value: s.default || ""});
      const next = button(L.next, () => answer(input.value), true);
      input.onkeydown = e => { if (e.key === "Enter") next.click(); };
      out.push(input, el("div", {className: "pair"}, next));
      setTimeout(() => input.focus());
    }
  } else {
    out.push(line("big wait", "…"), line("name", T(s.answer || s.busy || s.say)), line("note", (s.say || s.busy || "").startsWith(LOGIN) ? L.installLogin : L.installWait));
  }
  draw(L.install, back, ...out);
}

const start_installer = () => listen("install", async e => {
  const news = e.payload;
  if (news.busy === "" && step && !step.ask) return;   // over, the next line says what comes now
  step = news;
  if (news.done) await load();
  if (page === installer) installer();
});
