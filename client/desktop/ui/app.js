"use strict";
const {invoke} = window.__TAURI__.core, {listen} = window.__TAURI__.event;
const $ = id => document.getElementById(id);
const LISTEN = ["#ff9f43", "#ff5a36", "#ff3d7f", "#d946ef", "#a855f7"], SPEAK = [...LISTEN].reverse();
const mac = navigator.userAgent.includes("Mac"), TOP = mac ? 62 : 36;   // below the buttons of the window
let view = {state: "ready", answer: []}, shown = "";

// ---------------------------------------------------------------- the four looks of the box: button, listen, think, text

const LOOKS = {
  button: ["open", "mute", "ball", "state", "hint"],
  listen: ["wave", "state", "hint"],
  think: ["open", "mute", "think", "text", "state", "hint"],
  text: ["text", "hint", "bar"],
};

function look(v) {
  if (v.state === "listening") return "listen";
  if (v.state === "sending" || v.state === "thinking") return v.answer.length ? "text" : "think";
  if (v.state === "speaking" || v.state === "done") return "text";
  return "button";
}

function words(v) {
  switch (v.state) {
  case "listening": return [`${L.listening}\n${Math.floor(v.seconds / 60)}:${String(v.seconds % 60).padStart(2, "0")}`, v.latched ? L.latched : v.seconds ? L.held : ""];
  case "sending": return [L.sending, ""];
  case "thinking": return [L.thinking, L.thinkingHint];
  case "speaking": return ["", L.speakingHint];
  case "done": return ["", v.error ? L.errors[v.error].replace("\n", ". ") : L.doneHint];
  case "error": {
    const [head, ...rest] = (L.errors[v.error] || L.error).split("\n");
    return [head, [...rest, v.detail && v.error === "refused" ? v.detail : ""].filter(Boolean).join("\n")];
  }
  }
  return [L.ready, L.readyHint];
}

function show(v) {
  view = v;
  const now = look(v), [state, hint] = words(v);
  $("talk").dataset.look = now;
  for (const e of $("talk").children) e.classList.toggle("on", e.id === "drag" || LOOKS[now].includes(e.id) || (e.id === "again" && v.unsent && now === "button"));
  $("state").textContent = state;
  $("hint").textContent = v.new && now !== "listen" ? L.newHint : hint;
  for (const id of ["mute", "mute2"]) {
    $(id).classList.toggle("muted", v.muted);
    icon(id, v.muted ? "mute" : "loud");
  }
  $("pause").classList.toggle("muted", v.paused);
  icon("pause", v.paused ? "play" : "pause");
  $("pause").style.visibility = v.state === "speaking" ? "" : "hidden";
  $("small").style.display = v.state === "speaking" ? "" : "none";
  $("middle").querySelector("svg").style.display = v.state === "speaking" ? "none" : "";
  // Only what is new: a selection in the text must survive
  if ($("question").textContent !== v.question) $("question").textContent = v.question;
  const box = $("answer"), text = JSON.stringify([v.question, v.answer]);
  if (text !== shown) {
    const goes_on = v.answer.length && box.children.length <= v.answer.length && [...box.children].every((p, i) => p.textContent === v.answer[i]);
    if (!goes_on) box.replaceChildren();
    for (const part of v.answer.slice(box.children.length)) box.append(Object.assign(document.createElement("p"), {textContent: part}));
    shown = text;
  }
  place(now);
}

function icon(id, name) {
  $(id).querySelector("use").setAttribute("href", "#i-" + name);
}

function place(now) {
  const state = $("state"), hint = $("hint"), text = $("text"), high = hint.textContent ? hint.offsetHeight : 0;
  const y = {button: 316, listen: 56, think: 392, text: 316}[now];
  state.style.top = y + "px";
  hint.style.top = (now === "listen" ? 390 : now === "text" ? 368 - high : y + state.offsetHeight + 6) + "px";
  const question = $("question").style;
  question.textAlign = now === "think" ? "center" : "";
  question.color = now === "think" ? "var(--fg)" : "";
  if (now === "think") {
    text.style.maxHeight = "200px";
    text.style.height = "auto";
    text.style.top = 150 - Math.min(text.offsetHeight, 200) / 2 + "px";
  } else {
    const down = text.scrollHeight - text.scrollTop - text.clientHeight < 60;
    text.style.maxHeight = "";
    text.style.top = TOP + "px";
    text.style.height = 368 - high - 8 - TOP + "px";
    if (down) text.scrollTop = text.scrollHeight;
  }
}

// ---------------------------------------------------------------- the wave, as wave_draw() in ui_parts.c

let level = 0, frame = 0;
setInterval(() => {
  const big = view.state === "listening";
  if (!big && view.state !== "speaking") return;
  level += ((view.paused ? 0 : view.level) - level) * 0.4;
  frame++;
  const c = $(big ? "wave" : "small"), g = c.getContext("2d"), n = big ? 11 : 15, wide = big ? 13 : 7, gap = big ? 10 : 6;
  const w = c.width / 2, h = c.height / 2, phase = frame * 0.55, colors = big ? LISTEN : SPEAK;
  g.setTransform(2, 0, 0, 2, 0, 0);
  g.clearRect(0, 0, w, h);
  for (let k = 0; k < n; k++) {
    const d = (k - (n - 1) / 2) / (n / 2);
    const shape = (1 - 0.75 * d * d) * (0.62 + 0.38 * Math.sin(k * 1.9 + phase) * Math.cos(k * 0.7 - phase * 0.6));
    const v = wide + (h - wide) * level * shape;
    g.fillStyle = colors[Math.floor(k * colors.length / n)];
    g.beginPath();
    g.roundRect(w / 2 - (n * (wide + gap) - gap) / 2 + k * (wide + gap), h / 2 - v / 2, wide, v, wide / 2);
    g.fill();
  }
}, 60);

// ---------------------------------------------------------------- keys

const act = what => invoke("act", {what});
let down = false;   // by the mouse or the space bar in this window

function press() {
  if (!down) act("down");
  down = true;
}

function release() {
  if (down) act("up");
  down = false;
}

for (const id of ["ball", "middle"]) $(id).addEventListener("pointerdown", press);
for (const id of ["wave", "state", "think", "talk"]) $(id).addEventListener("pointerdown", e => {
  if (e.target.id === id && (view.state === "listening" || (view.state === "thinking" && e.offsetY + (id === "talk" ? 0 : 480) >= 270))) press();
});
addEventListener("pointerup", release);
addEventListener("blur", release);
addEventListener("keydown", e => {
  if (!$("settings").hidden) {
    if (e.key === "Escape" && !wanted) close();
    return;
  }
  if (e.code === "Space") {
    e.preventDefault();
    if (!e.repeat) press();
  } else if (e.key === "Escape") act("stop");
});
addEventListener("keyup", e => {
  if (e.code === "Space") {
    e.preventDefault();   // not a click on the button that has the focus
    release();
  }
});
$("mute").onclick = $("mute2").onclick = () => act("mute");
$("pause").onclick = () => act("pause");
$("again").onclick = () => act("again");
addEventListener("contextmenu", e => { if (!getSelection().toString()) e.preventDefault(); });

// ---------------------------------------------------------------- settings

let wanted = false;   // the next keys are the new shortcut
const NAMES = mac ? {Control: "⌃", Alt: "⌥", Shift: "⇧", Super: "⌘"} : {Control: "Ctrl", Super: "Win"};
const nice = keys => keys.split("+").map(k => NAMES[k] || k.replace(/^(Key|Digit)/, "")).join(mac ? " " : " + ");

function result(text, good) {
  $("result").textContent = text;
  $("result").className = good ? "good" : text ? "bad" : "";
}

function fill(select, devices, chosen) {
  const option = (value, text) => Object.assign(document.createElement("option"), {value, textContent: text});
  select.replaceChildren(option("", L.system), ...devices.map(([id, name]) => option(id, name)));
  select.value = devices.some(([id]) => id === chosen) ? chosen : "";
}

async function settings() {
  invoke("room", {settings: true});
  $("settings").hidden = false;
  result("", false);
  const p = await invoke("page");
  $("server").textContent = p.server || L.connectHint;
  fill($("mics"), p.microphones, p.devices.microphone);
  fill($("speakers"), p.speakers, p.devices.speaker);
  $("keys").textContent = nice(p.shortcut);
  $("keys").dataset.keys = p.shortcut;
  $("auto").checked = p.autostart;
  $("version").textContent = "Kiste " + p.version;
}

function close() {
  $("settings").hidden = true;
  invoke("room", {settings: false});
  $("link").value = "";
}

$("open").onclick = settings;
$("close").onclick = close;
$("connect").onclick = async () => {
  $("connect").disabled = true;
  try {
    $("server").textContent = await invoke("connect", {text: $("link").value});
    $("link").value = "";
    result(L.connected, true);
  } catch (e) {
    result((L.errors[e] || L.error).replace("\n", ". "), false);
  }
  $("connect").disabled = false;
};
$("link").onkeydown = e => { if (e.key === "Enter") $("connect").click(); };
$("mics").onchange = $("speakers").onchange = () => invoke("choose", {devices: {microphone: $("mics").value || null, speaker: $("speakers").value || null}});
$("auto").onchange = async e => { e.target.checked = await invoke("autostart", {on: e.target.checked}); };
$("keys").onclick = () => {
  wanted = true;
  $("keys").textContent = L.press;
  $("keys").classList.add("wait");
};
$("keys").onblur = () => done($("keys").dataset.keys);
$("keys").onkeydown = async e => {
  if (!wanted) return;
  e.preventDefault();
  e.stopPropagation();
  if (e.key === "Escape") return done($("keys").dataset.keys);
  if (/^(Control|Alt|Shift|Meta)/.test(e.code) || !e.code) return;
  const keys = [e.ctrlKey && "Control", e.altKey && "Alt", e.shiftKey && "Shift", e.metaKey && "Super", e.code].filter(Boolean);
  if (keys.length < 2 && !/^F\d+$/.test(e.code)) return;   // a letter alone could not be typed any more
  const all = keys.join("+");
  if (await invoke("shortcut", {keys: all})) done(all);
  else {
    wanted = false;
    $("keys").textContent = L.taken;
  }
};

function done(keys) {
  wanted = false;
  $("keys").dataset.keys = keys;
  $("keys").textContent = nice(keys);
  $("keys").classList.remove("wait");
}

// ---------------------------------------------------------------- start

document.documentElement.classList.toggle("mac", mac);
document.documentElement.lang = L === TEXTS.de ? "de" : "en";
for (const [id, text] of Object.entries({"t-server": L.server, connect: L.connect, "t-mic": L.microphone, "t-speaker": L.speaker, "t-key": L.key, "t-auto": L.autostart, again: L.again}))
  $(id).textContent = text;
$("settings").querySelector("h1").textContent = L.settings;
$("link").placeholder = L.paste;
invoke("menu", {open: L.open, new: L.fresh, quit: L.quit});
listen("view", e => show(e.payload)).then(async () => show(await invoke("view")));
