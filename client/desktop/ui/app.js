"use strict";
const {invoke} = window.__TAURI__.core, {listen} = window.__TAURI__.event;
const $ = id => document.getElementById(id);
document.documentElement.lang = L === TEXTS.de ? "de" : "en";
// An iPhone says "like Mac OS X"
const phone = /iPhone|Android/.test(navigator.userAgent), mac = !phone && navigator.userAgent.includes("Mac"), TOP = 62;   // below the buttons of the window and the arrow back
let view = {state: "ready", answer: []}, shown = "";

// ---------------------------------------------------------------- the four looks of the box: button, listen, think, text

const LOOKS = {
  button: ["quota", "apps", "open", "mute", "modes", "kinds", "ball", "list", "state", "hint"],
  listen: ["wave", "state", "hint"],
  think: ["mute", "think", "text", "state", "hint"],
  text: ["text", "hint", "bar"],
};

function look_of(v) {
  if (v.state === "listening") return "listen";
  if (v.state === "sending" || v.state === "thinking") return v.answer.length ? "text" : "think";
  if (v.state === "writing") return "think";
  if (v.state === "speaking" || (v.state === "done" && (mode !== "dictation" || v.question || v.about))) return "text";   // a dictation is read in its frame
  return "button";
}

const wrong = v => (L.errors[v.error] || L.error).replace("%", v.detail);

function words(v) {
  switch (v.state) {
  case "listening": return [`${!v.dictation ? L.listening : v.to ? L.dictatingTo.replace("%", v.to) : L.dictating}\n${Math.floor(v.seconds / 60)}:${String(v.seconds % 60).padStart(2, "0")}`, v.latched ? (v.dictation ? L.latchedWrite : L.latched) : v.seconds ? (v.dictation ? L.heldWrite : L.held) : ""];
  case "sending": return [L.sending, ""];
  case "writing": return [L.writing, ""];
  case "thinking": return [L.thinking, ""];
  case "speaking": return ["", ""];
  case "done": if (look_of(v) === "button") break;
    return ["", v.error ? wrong(v).replace("\n", ". ") : ""];
  case "error": {
    const [head, ...rest] = wrong(v).split("\n");
    return [head, [...rest, v.detail && v.error === "refused" ? v.detail : ""].filter(Boolean).join("\n")];
  }
  }
  return ["", in_frame(v)];
}

function show(v) {
  const over = v.about && v.state === "ready" && view.about && view.state !== "ready";   // nothing said, or thrown away
  view = v;
  if (over) return leave();
  if (v.state === "listening") read_from = null;   // something new, that does not belong there
  draw_modes();
  const now = look_of(v), [state, hint] = words(v), frame = now === "button" && v.state !== "error", busy = frame && mode === "meeting" && meet.phase !== "idle";
  $("talk").dataset.look = now;
  $("talk").className = now !== "button" ? "" : frame ? `frame ${mode} ${busy ? meet.phase : ""}` : `error ${mode === "meeting" ? "" : mode}`;
  const on = id => {
    if (id === "drag") return true;
    if (id === "again") return v.unsent && now === "button";
    if (["time", "loud", "hold"].includes(id)) return busy && (id === "time" || meet.phase === "recording");
    if (id === "undo") return mode === "dictation" && frame && !busy && !!v.changed && !v.error;
    if (id === "modes") return now === "button" && !v.about && v.error !== "setup";   // also with an error, or there would be no way out
    if (id === "kinds") return choosing && on("modes");
    if (id === "list" && !frame) return false;
    if (busy && ["list", "quota", "apps", "open"].includes(id)) return false;
    if (id === "leave") return (v.state === "done" && !frame) || (!!v.about && now === "button");
    if (id === "rec") return meet.phase !== "idle" && !busy && now !== "text" && !on("leave");
    return LOOKS[now].includes(id) && !(id === "apps" && v.unsent) && !(v.about && ["quota", "apps"].includes(id));
  };
  for (const e of $("talk").children) e.classList.toggle("on", on(e.id));
  draw_dictation(v);
  $("state").textContent = state;
  $("hint").classList.toggle("bad", frame && !!(mode === "meeting" ? meet.error && meet.phase === "idle" : v.error));
  $("hint").textContent = v.new && now !== "listen" && !(frame && mode !== "ask") ? L.newHint : hint;
  $("talk").classList.toggle("changed", on("undo"));
  $("undo").textContent = L.undo[v.changed] || "";
  $("talk").classList.toggle("calm", frame && !busy && !$("hint").textContent && !v.changed);   // then the buttons have more room
  for (const id of ["mute", "mute2"]) {
    $(id).classList.toggle("muted", v.muted);
    icon(id, v.muted ? "mute" : "loud");
    $(id).ariaLabel = v.muted ? L.soundOn : L.soundOff;
  }
  $("pause").classList.toggle("muted", v.paused);
  icon("pause", v.paused ? "play" : "pause");
  $("pause").ariaLabel = v.paused ? L.resume : L.pause;
  for (const id of ["ball", "middle"]) $(id).ariaLabel = v.state === "listening" ? L.send : ["speaking", "sending", "thinking"].includes(v.state) ? L.stop : L.talk;
  $("pause").style.visibility = v.state === "speaking" ? "" : "hidden";
  $("middle").className = `${v.state === "speaking" ? "speaks" : ["sending", "thinking"].includes(v.state) ? "works" : "over"} ${mode === "kids" ? "kids" : ""}`;
  // Only what is new: a selection in the text must survive
  if ($("question").textContent !== v.question) $("question").textContent = v.question;
  const box = $("answer"), text = JSON.stringify([v.question, v.answer]);
  if (text !== shown) {
    const goes_on = v.answer.length && box.children.length <= v.answer.length && [...box.children].every((p, i) => p.textContent === v.answer[i]);
    if (!goes_on) { box.replaceChildren(); by_hand = 0; $("text").scrollTop = 0; }
    for (const part of v.answer.slice(box.children.length)) box.append(Object.assign(document.createElement("p"), {textContent: part}));
    shown = text;
  }
  place(now);
  if (now === "text") follow(v);
  dictation_show();
  $("time").textContent = busy ? length(meet.seconds) : "";
  $("loud").firstChild.style.width = meet.level * 100 + "%";
}

function icon(id, name) {
  $(id).querySelector("use").setAttribute("href", "#i-" + name);
}

let by_hand = 0, goal = 0;   // when somebody scrolled the answer themselves

// The text goes along with the voice, a line at a time. Whoever scrolls or marks something is left alone, until they are back at that place
function follow(v) {
  const text = $("text"), part = $("answer").children[Math.floor(v.read)];
  if (v.state !== "speaking" || !part) return;
  const line = 31, y = part.offsetTop + part.offsetHeight * (v.read % 1);
  goal = Math.max(0, Math.min(Math.floor((y - text.clientHeight * .4) / line) * line, text.scrollHeight - text.clientHeight));
  if (by_hand && Date.now() - by_hand > 1500 && Math.abs(text.scrollTop - goal) < 2 * line) by_hand = 0;
  if (!by_hand && Math.abs(text.scrollTop - goal) > 1) text.scrollTo({top: goal, behavior: "smooth"});
}

for (const what of ["wheel", "pointerdown", "touchmove"]) $("text").addEventListener(what, () => { by_hand = Date.now(); }, {passive: true});

function place(now) {
  const state = $("state"), hint = $("hint"), text = $("text"), high = hint.textContent ? hint.offsetHeight : 0;
  const frame = $("talk").classList.contains("frame"), low = $("talk").matches(".recording, .saving");
  const y = {button: 300, listen: 56, think: 392, text: 316}[now];
  state.style.top = y + "px";
  hint.style.top = (frame ? low ? 376 : 352 : now === "listen" ? 390 : now === "text" ? 368 - high : y + state.offsetHeight + (now === "button" ? 3 : 6)) + "px";
  const question = $("question").style;
  question.textAlign = now === "think" ? "center" : "";
  question.color = now === "think" ? "var(--fg)" : "";
  if (now === "think") {
    text.style.maxHeight = "200px";
    text.style.height = "auto";
    text.style.top = 150 - Math.min(text.offsetHeight, 200) / 2 + "px";
  } else {
    text.style.maxHeight = "";
    text.style.top = TOP + "px";
    text.style.height = 368 - high - 8 - TOP + "px";
  }
}

// ---------------------------------------------------------------- the wave, as wave_draw() in ui_parts.c

let level = 0, frame = 0;

const wave_colors = big => view.about || !["kids", "dictation"].includes(view.dictation ? "dictation" : mode) ? (big ? design.listen : design.speak) : design.looks[view.dictation ? "dictation" : mode];

function wave_lines(g, w, h, phase, colors) {
  [1, .7, .45].forEach((size, i) => {
    g.beginPath();
    for (let x = 0; x <= w; x += 3) {
      const d = x / w * 2 - 1, y = h / 2 + Math.sin(x * 9 / w + phase * (.5 + i * .12) + i) * (h / 2 - 3) * Math.max(level, .06) * size * (1 - d * d) ** 2;
      if (x) g.lineTo(x, y); else g.moveTo(x, y);
    }
    g.strokeStyle = colors[i];
    g.globalAlpha = size;
    g.lineWidth = 3;
    g.stroke();
  });
  g.globalAlpha = 1;
}

setInterval(() => {
  const big = view.state === "listening";
  if (!big && view.state !== "speaking") return;
  level += ((view.paused ? 0 : view.level) - level) * 0.4;
  frame++;
  const c = $(big ? "wave" : "small"), g = c.getContext("2d"), n = big ? 11 : 15, wide = big ? 13 : 7, gap = big ? 10 : 6;
  const w = c.width / 2, h = c.height / 2, phase = frame * 0.55, colors = wave_colors(big);
  g.setTransform(2, 0, 0, 2, 0, 0);
  g.clearRect(0, 0, w, h);
  if (design.wave === "lines") return wave_lines(g, w, h, phase, colors);
  for (let k = 0; k < n; k++) {
    const d = (k - (n - 1) / 2) / (n / 2);
    const shape = (1 - 0.75 * d * d) * (0.62 + 0.38 * Math.sin(k * 1.9 + phase) * Math.cos(k * 0.7 - phase * 0.6));
    const v = wide + (h - wide) * level * shape;
    g.fillStyle = colors[Math.floor(k * colors.length / n)];
    if (design.wave === "blocks") {   // little squares, one above the other
      const x = w / 2 - (n * (wide + gap) - gap) / 2 + k * (wide + gap), more = Math.round((v / 2 - wide / 2) / (wide + 3));
      for (let j = -more; j <= more; j++) g.fillRect(x, h / 2 - wide / 2 + j * (wide + 3), wide, wide);
      continue;
    }
    g.beginPath();
    g.roundRect(w / 2 - (n * (wide + gap) - gap) / 2 + k * (wide + gap), h / 2 - v / 2, wide, v, wide / 2);
    g.fill();
  }
}, 60);

// ---------------------------------------------------------------- keys

const act = what => invoke("act", {what});
let down = "";   // by the mouse or the space bar in this window: as which of the two keys

function press() {
  if (down) return;
  down = writes(view) ? "dictate_" : "ask";
  act(down === "ask" ? "down" : down + "down");
}

function release() {
  const was = down;
  down = "";
  if (was) act(was === "ask" ? "up" : was + "up");
}

$("middle").addEventListener("pointerdown", press);
$("ball").addEventListener("pointerdown", () => mode === "meeting" && $("talk").classList.contains("frame") ? hold() : press());
for (const id of ["wave", "state", "think", "talk"]) $(id).addEventListener("pointerdown", e => {
  if (e.target.id === id && (view.state === "listening" || (view.state === "thinking" && e.offsetY + (id === "talk" ? 0 : 480) >= 270))) press();
});
for (const what of ["pointerup", "pointercancel"]) addEventListener(what, release);
addEventListener("blur", release);
addEventListener("keydown", e => {
  if (!$("settings").hidden) {
    if (wanted) new_key(e);
    else if (e.key === "Escape") $("back").click();
    return;
  }
  if (e.code === "Space") {
    e.preventDefault();
    if (!e.repeat && !(mode === "meeting" && $("talk").classList.contains("frame"))) press();
  } else if (e.key === "Escape") view.state === "done" ? home_again() : view.about && view.state === "error" ? leave() : act("stop");
});
addEventListener("keyup", e => {
  if (e.code === "Space") {
    e.preventDefault();   // not a click on the button that has the focus
    release();
  }
});
$("mute").onclick = $("mute2").onclick = () => act("mute");
$("pause").onclick = () => act("pause");
function home_again() {
  if (view.about) return leave();
  act("home");
  if (read_from) open_page(talk, ...read_from);
  read_from = null;
}

$("again").onclick = () => act("again");
$("undo").onclick = () => act("undo");
addEventListener("contextmenu", e => { if (!getSelection().toString()) e.preventDefault(); });

// ---------------------------------------------------------------- the quota, as UsageApp.cpp: a small ring at the start, behind it both

let usage = null;   // what the server said last, at: when that was
const now_there = () => usage.updated ? usage.updated + (usage.age_s || 0) + (Date.now() - usage.at) / 1000 : Date.now() / 1000;
const known = l => l && typeof l.used === "number";
const amount = l => l.value || (known(l) ? `${Math.round(l.used * 100)} %` : "-");
const alarm = l => l.status !== "allowed" || l.used >= .9;

async function quota(fresh = false) {
  const at = active, news = servers[at] ? await invoke("usage", {fresh}) : null;
  if (at !== active) return;   // changed over meanwhile
  if (news) usage = {...news, limits: news.limits || [], at: Date.now()};
  else if (usage) usage.error = "unreachable";   // the old values stay
  ring();
  if (page === rings) rings();
}
setInterval(() => { if (!document.hidden) quota(); }, 60000);

/// Circles around the middle of a square: [limit, colour, diameter, width], with the share of the period that is over as a mark.
function circles(size, list, mark) {
  const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg"), c = size / 2;
  const add = (kind, props) => Object.entries(props).reduce((e, [k, v]) => (e.setAttribute(k, v), e), svg.appendChild(document.createElementNS(svg.namespaceURI, kind)));
  svg.setAttribute("class", "ring");
  svg.setAttribute("viewBox", `0 0 ${size} ${size}`);
  for (const [l, color, wide, width] of list) {
    const r = (wide - width) / 2, circle = {cx: c, cy: c, r, "stroke-width": width, transform: `rotate(-90 ${c} ${c})`};
    add("circle", {...circle, style: `stroke: color-mix(in srgb, var(${color}) 20%, var(--card))`});
    const used = known(l) ? Math.min(1, Math.max(0, l.used)) : 0;
    if (used) add("circle", {...circle, pathLength: 1, "stroke-dasharray": `${used} 2`, "stroke-linecap": "round", style: `stroke: var(${alarm(l) ? "--bad" : color})`});
    if (!mark || !l?.window_s || !l.resets_at) continue;
    const over = Math.min(1, Math.max(0, 1 - (l.resets_at - now_there()) / l.window_s));
    for (const [w, paint] of [[5, "--bg"], [2, "--fg"]]) add("line", {x1: c + r - width / 2, x2: c + r + width / 2, y1: c, y2: c, "stroke-width": w, transform: `rotate(${360 * over - 90} ${c} ${c})`, style: `stroke: var(${paint})`});
  }
  return svg;
}

function ring() {
  const l = usage?.limits[0], svg = circles(62, [[l, "--ring0", 62, 8]]);
  const text = svg.appendChild(document.createElementNS(svg.namespaceURI, "text"));
  text.setAttribute("x", 31);
  text.setAttribute("y", 31);
  text.textContent = known(l) ? Math.round(l.used * 100) : "";
  $("quota").replaceChildren(svg);
  $("quota").ariaLabel = l ? `${L.quota} ${amount(l)}` : L.quota;
}

function resets(l) {   // reset_text() in usage_text.h
  if (l.status !== "allowed") return L.usedUp;
  if (!l.resets_at) return "";
  const left = l.resets_at - now_there(), then = new Date(l.resets_at * 1000), date = how => then.toLocaleString(document.documentElement.lang, how);
  if (left <= 0) return L.resetsNow;
  if (left < 3600) return `${L.resetsIn} ${Math.ceil(left / 60)} min`;
  if (left < 86400) return `${L.resetsIn} ${Math.floor(left / 3600)} h ${Math.floor(left % 3600 / 60)} min`;
  return `${L.resets} ${left < 7 * 86400 ? date({weekday: "short"}).replace(".", "") + " " + date({hour: "2-digit", minute: "2-digit", hour12: false}) : date({day: "numeric", month: "short"})}`;
}

function rings() {
  const [a, b] = usage?.limits || [], why = !servers[active] ? L.none : usage ? L.noQuota : L.loading;
  const text = (id, textContent, l) => el("p", {id, textContent, style: l && alarm(l) ? "color: var(--bad)" : ""});
  const foot = (l, color) => l && resets(l) && el("span", {}, el("i", {style: `background: var(${color})`}), resets(l));
  const box = el("div", {id: "rings"}, circles(300, [[a, "--ring0", 300, 22], ...(b || !a ? [[b, "--ring1", 236, 22]] : [])], true),
    text("used", a ? amount(a) : "", a), text("of", a ? (a.value ? a.of || a.label : `${a.label} ${L.used}`) : why),
    text("used2", b ? `${amount(b)} ${b.label}` : a?.value && known(a) ? `${Math.round(a.used * 100)} %` : "", b),
    el("footer", {}, foot(a, "--ring0"), [a, b].some(l => l?.window_s && l.resets_at) && el("span", {}, el("i", {className: "time"}), L.time), foot(b, "--ring1")));
  box.onclick = () => { $("side").textContent = L.loading; quota(true); };
  draw(usage?.name || L.quota, close, box);
  const old = usage ? (usage.age_s || 0) + (Date.now() - usage.at) / 1000 : 0;
  $("side").textContent = !usage ? "" : usage.error ? L.failed : old < 60 ? L.justNow : L.ago.replace("%", Math.floor(old / 60));
}

// ---------------------------------------------------------------- settings: tiles, and behind each one a page

let page = null, p = null, servers = [], active = 0;   // page: the open one, a function that draws it
let wanted = "";   // "shortcut" or "dictate": the next keys are the new ones for it
const PLACES = ["home", "work", "cloud", "other"];
const NAMES = mac ? {Control: "⌃", Alt: "⌥", Shift: "⇧", Super: "⌘"} : {Control: document.documentElement.lang === "de" ? "Strg" : "Ctrl", Super: "Win"};
const nice = keys => keys.split("+").map(k => NAMES[k] || k.replace(/^(Key|Digit)/, "")).join(mac ? " " : " + ");
const say = e => (L.errors[e] || L.error).replace("\n", ". ");

function el(tag, props = {}, ...children) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props)) k in e ? e[k] = v : e.setAttribute(k, v);
  e.append(...children.filter(Boolean));
  return e;
}

function symbol(name) {
  const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg"), use = document.createElementNS("http://www.w3.org/2000/svg", "use");
  use.setAttribute("href", "#i-" + name);
  svg.append(use);
  return svg;
}

const square = (name, i) => el("span", {className: "icon", style: `--i: var(--p${i % 4})`}, symbol(name));
const line = (className, textContent) => el("p", {className, textContent});
const button = (textContent, onclick, main) => el("button", {className: main ? "do main" : "do", textContent, onclick});

function item(name, {icon, detail, onclick, end, on}) {
  const e = el("button", {className: "item", onclick}, icon, el("div", {}, line("name", name), detail), end);
  if (on !== undefined) e.ariaChecked = on;
  return e;
}

function draw(title, back, ...content) {
  $("title").textContent = title;
  $("side").textContent = "";
  $("back").onclick = back;
  $("page").replaceChildren(...content.filter(Boolean));
  $("page").scrollTop = 0;
}

function go(to, ...with_) {
  wanted = "";
  page = to;
  return to(...with_);
}

const local = url => /^https?:\/\/(localhost|127\.|\[::1\])/.test(url);
const called = s => s.name || (local(s.url) ? L.here : L.places[s.place] || L.places.other);

async function load() {
  [servers, active] = await invoke("servers");
  look_for_others(true);
  invoke("called", {names: servers.map(called)});
  show(view);
  usage = null;
  ring();
  quota();
}

let came = null;   // where the choice of the server goes back to: settings or apps

function settings() {
  open_page(home);
  return fill();
}

/// What the tiles show. Whoever opens a page behind them directly needs it too: the way back leads there.
async function fill() {
  const news = await invoke("page");   // looks for microphones, that takes a moment
  p = news;
  if (page === home) home();
}

function close() {
  $("settings").hidden = true;
  $("page").replaceChildren();   // a pasted connection does not stay there
  page = null;
  look_at_news();
}

function home() {
  const device = (list, id) => (list.find(d => d[0] === id) || [])[1] || L.system;
  const tiles = [
    [servers[active]?.place || "other", L.server, servers[active] ? called(servers[active]) : L.none, choose],
    !phone && ["mic", L.microphone, p && device(p.microphones, p.devices.microphone), () => sounds("microphone")],
    ["loud", L.speaker, p && device(p.speakers, p.devices.speaker), () => sounds("speaker")],
    !phone && ["keyboard", L.keys, p && nice(p.shortcut), keys],
    phone ? ["window", L.design, " ", windows] : ["window", L.window, p && (p.on_top ? L.onTopShort : L.normal), windows],
    phone && ["apps", "Widget", " ", widget],
    ["info", L.about, p && "Kiste " + p.version, about],
  ];
  draw(L.settings, close, tiled(tiles.filter(Boolean)));
}

/// Tiles, and behind each one a page: [symbol, name, detail, page]
function tiled(all) {
  const from = page;
  return el("div", {className: "tiles"}, ...all.map(([symbol, name, detail, to], i) =>
    el("button", {className: "tile", onclick: () => { came = from; if (p || to === choose) go(to); }}, square(symbol, i), el("div", {}, line("name", name), line("detail", detail || "…")))));
}

/// As the pages with tiles on the box. A new app brings its own.
function apps() {
  draw(L.apps, close, tiled([[servers[active]?.place || "other", L.server, servers[active] ? called(servers[active]) : L.none, choose]]));
}

function choose() {
  const rows = servers.map((s, i) => {
    const state = line("detail", L.checking), pen = el("span", {className: "pen", role: "button", ariaLabel: L.name}, symbol("pen"));
    pen.onclick = e => { e.stopPropagation(); go(edit, i); };
    invoke("reachable", {at: i}).then(ok => {
      state.textContent = ok ? L.reachable : L.unreachable;
      state.classList.add(ok ? "good" : "bad");
    });
    const row = item(called(s), {icon: square(s.place, i), detail: state, end: pen, on: i === active, onclick: async () => {
      await invoke("use_server", {at: i});
      await load();
      if (page === choose) close();
    }});
    if (i === active) row.insertBefore(symbol("ok"), pen);
    return row;
  });
  draw(L.server, () => go(came || home), ...rows, item(L.add, {icon: square("plus", servers.length), onclick: () => go(edit)}),
    !phone && !servers.some(s => local(s.url)) && item(L.install, {icon: square("home", servers.length + 1), detail: line("detail", L.here), onclick: () => go(server_first)}));
}

// Without a server nothing works. It is set up in a terminal; when it is ready the connection comes by itself.
function server_first(started) {
  const back = () => servers.length ? go(choose) : go(home);
  const start = () => invoke("install").then(() => server_first(true), e => draw(L.install, back, line("name", L.error), line("note bad", String(e))));
  draw(L.install, back, line("note", started ? L.installTerminal : L.installWhat),
    el("div", {className: "pair"}, button(L.installHave, () => go(edit)), button(started ? L.installAgain : L.installGo, start, !started)));
}

function edit(at, given) {   // given: a connection that came with a link
  const s = servers[at];
  let place = s ? s.place : servers.length ? "other" : "home";
  const link = el("input", {type: "password", autocomplete: "off", spellcheck: false, placeholder: s ? L.keep : L.paste});
  const name = el("input", {maxLength: 20, spellcheck: false, value: s ? s.name : ""});
  const note = line("note", given ? given[0] : s ? s.url : L.linkHint);
  if (given) link.value = given[1];
  const places = el("div", {className: "places"}, ...PLACES.map(v => el("button", {title: L.places[v], ariaLabel: L.places[v], onclick: () => { place = v; mark(); }}, symbol(v))));
  const label = line("label", "");
  const mark = () => {
    [...places.children].forEach((b, i) => b.ariaChecked = PLACES[i] === place);
    label.textContent = `${L.place} ${L.places[place]}`;
    name.placeholder = s && local(s.url) ? L.here : L.places[place];
  };
  const save = button(s ? L.save : L.connect, async () => {
    save.disabled = true;
    note.className = "note";
    note.textContent = L.testing;
    try {
      await invoke("set_server", {at: s ? at : null, name: name.value, place, text: link.value});
      await load();
      if (note.isConnected) go(choose);
    } catch (e) {
      note.textContent = say(e);
      note.classList.add("bad");
    }
    save.disabled = false;
  }, true);
  link.onkeydown = name.onkeydown = e => { if (e.key === "Enter") save.click(); };
  mark();
  draw(s ? called(s) : L.add, () => go(choose), line("label", L.link), link, note, line("label", L.name), name, label, places,
    el("div", {className: "pair"}, s && button(L.remove, () => go(remove, at)), save));
  if (given) save.focus(); else if (!s) link.focus();
}

// The page of `kiste phone` was tapped. Whether that is really the own server, only its owner can say
async function offered() {
  const given = phone && await invoke("offered");
  if (!given) return false;
  await load();
  const known = servers.findIndex(s => s.url === given[0]);
  $("settings").hidden = false;
  go(edit, known < 0 ? undefined : known, given);
  fill();
  return true;
}

function remove(at) {
  const back = () => go(edit, at);
  draw(L.removeAsk, back, line("name", called(servers[at])), line("note", L.removeHint), el("div", {className: "pair"}, button(L.cancel, back),
    button(L.remove, async () => {
      await invoke("remove_server", {at});
      await load();
      go(choose);
    }, true)));
}

function sounds(which) {
  const chosen = p.devices[which] ?? "", list = p[which + "s"];
  const known = list.some(([id]) => id === chosen) ? chosen : "";
  page = () => sounds(which);
  draw(L[which], () => go(home), ...[["", L.system], ...list].map(([id, name]) => item(name, {end: id === known && symbol("ok"), on: id === known, onclick: () => {
    p.devices[which] = id || null;
    invoke("choose", {devices: p.devices});
    sounds(which);
  }})), which === "speaker" && flip(L.chime, p.chime, async on => { await invoke("chime", {on}); return p.chime = on; }), which === "speaker" && line("note", L.chimeHint));
}

function keys() {
  const row = (which, symbol, i) => item(L[which], {icon: square(symbol, i), detail: line("detail", nice(p[which])), onclick: () => go(key, which)});
  draw(L.keys, () => go(home), row("shortcut", "mic", 0), row("dictate", "pen", 1),
    flip(L.correct, p.correct, async on => { await invoke("correct", {on}); return p.correct = on; }),
    p.from_box !== null && flip(L.fromBox, p.from_box, async on => p.from_box = await invoke("from_box", {on})), p.from_box !== null && line("note", L.fromBoxHint),
    ...(p.from_box !== null ? [line("label", L.called), name_field(), line("note", L.calledHint)] : []));
}

function name_field() {
  const large = s => s.charAt(0).toUpperCase() + s.slice(1), field = el("input", {maxLength: 20, spellcheck: false, autocomplete: "off", value: large(p.called), placeholder: large(p.kind)});
  field.onchange = async () => { p.called = await invoke("call_it", {name: field.value}); field.value = large(p.called); };
  field.onkeydown = e => { if (e.key === "Enter") field.blur(); };
  return field;
}

function key(which, error) {
  page = () => key(which);
  draw(L[which], () => go(keys), el("p", {className: wanted ? "big wait" : "big", textContent: wanted ? L.press : nice(p[which])}), error && line("note bad", error), line("note", L[which + "Hint"]),
    el("div", {className: "pair"}, button(wanted ? L.cancel : L.newKey, () => { wanted = wanted ? "" : which; key(which); }, !wanted)));
}

async function new_key(e) {
  e.preventDefault();
  const which = wanted, here = page;
  if (e.key === "Escape") return go(key, which);
  if (/^(Control|Alt|Shift|Meta)/.test(e.code) || !e.code || e.repeat) return;
  const keys = [e.ctrlKey && "Control", e.altKey && "Alt", e.shiftKey && "Shift", e.metaKey && "Super", e.code].filter(Boolean);
  if (keys.length < 2 && !/^F\d+$/.test(e.code)) return;   // a letter alone could not be typed any more
  wanted = "";
  const all = keys.join("+"), fine = await invoke("shortcut", {which, keys: all});
  if (fine) p[which] = all;
  if (page === here) key(which, fine ? "" : L.taken);
}

const flip = (name, on, set) => item(name, {on, end: el("span", {className: "switch"}), onclick: async e => {
  const row = e.currentTarget;
  row.ariaChecked = await set(row.ariaChecked !== "true");
}});

function windows() {
  const design = () => [line("label", L.design), ...design_rows(() => {
    const at = $("page").scrollTop;
    windows();
    $("page").scrollTop = at;
  })];
  if (phone) return draw(L.design, () => go(home), ...design().slice(1));
  draw(L.window, () => go(home), flip(L.onTop, p.on_top, async on => { await invoke("on_top", {on}); return p.on_top = on; }),
    flip(p.kind === "mac" ? L.toBar : L.toTray, p.to_tray, async on => { await invoke("to_tray", {on}); return p.to_tray = on; }),
    flip(L.autostart, p.autostart, async on => p.autostart = await invoke("autostart", {on})), ...design());
}

// The most useful part of the app on a phone, and nobody finds it alone
function widget() {
  const android = navigator.userAgent.includes("Android");
  draw("Widget", () => go(home), line("note", L.widget), ...(android ? [] : L.widgetSteps.map((s, i) => line("note", `${i + 1}. ${s}`))),
    android && el("div", {className: "pair"}, button(L.widgetAdd, () => invoke("widget"), true)));
}

function about() {
  const server = line("detail", servers[active] ? "…" : L.none);
  if (servers[active]) invoke("server_version", {at: active}).then(v => { server.textContent = v || L.unknown; });
  draw(L.about, () => go(home), item("Kiste", {detail: line("detail", p.version)}), item(servers[active] ? called(servers[active]) : L.server, {detail: server}),
    ...(p.seen ? [line("label", L.lastDictation), line("note seen", [p.seen[0] || L.unknown, p.seen[1], p.seen[2] || L.noTarget].filter(Boolean).join("\n"))] : []));
  if (phone) invoke("sounds").then(all => { if (all.length) $("page").append(line("label", L.microphone), line("note seen", all.join("\n"))); });   // whether it may listen without the app
}

$("open").onclick = () => settings();
$("apps").onclick = () => open_page(apps);
$("quota").onclick = () => {
  $("settings").hidden = false;
  go(rings);
  quota();
};

// ---------------------------------------------------------------- the window

// It can be taken wherever nothing else is: at its upper edge always, below only while a click there means nothing
const GRIPS = ["drag", "talk", "state", "hint", "time", "loud"];
let grip = null;

if (!phone) addEventListener("pointerdown", () => invoke("to_the_front"), true);

addEventListener("pointerdown", e => {
  const bar = e.target.id === "drag" || (e.target.closest("header") && !e.target.closest("button"));
  if (phone || e.button || !(bar || (GRIPS.includes(e.target.id) && !["listening", "thinking"].includes(view.state)))) return;
  grip = {x: e.clientX, y: e.clientY, moves: false};
  e.target.setPointerCapture(e.pointerId);
  invoke("drag", {begins: true});
});
addEventListener("pointermove", e => {
  if (!grip) return;
  if (!e.buttons) { grip = null; return; }   // let go where nobody told us
  if (!grip.moves && Math.hypot(e.clientX - grip.x, e.clientY - grip.y) < 6) return;   // a click with an unsteady hand
  grip.moves = true;
  invoke("drag", {begins: false});
});
for (const what of ["pointerup", "pointercancel", "blur"]) addEventListener(what, () => { grip = null; });

// ---------------------------------------------------------------- start

document.documentElement.classList.toggle("mac", mac);
document.documentElement.classList.toggle("phone", phone);
document.documentElement.classList.toggle("win", navigator.userAgent.includes("Windows"));
$("minimise").onclick = () => invoke("frame", {what: "minimise"});
$("shut").onclick = () => invoke("frame", {what: "close"});
$("again").textContent = L.again;
for (const [id, name] of Object.entries({apps: L.apps, open: L.settings, leave: L.back, back: L.back, minimise: L.minimise, shut: L.shut})) $(id).ariaLabel = name;   // a symbol says nothing to whoever has the screen read out
if (!phone) invoke("menu", {open: L.open, new: L.fresh, quit: L.quit});
start_meetings();
if (phone) listen("offered", offered);
listen("connected", async () => {
  await load();
  if (page === server_first) close();
  else if (page === choose) choose();
});
listen("view", e => show(e.payload)).then(async () => {
  show(await invoke("view"));
  await load();
  if (await offered() || servers.length) return;
  $("settings").hidden = false;   // the first start
  go(phone ? edit : server_first);
  fill();
});
