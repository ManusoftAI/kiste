"use strict";
// The page of apps behind the start, and the first of them: meetings, as MeetingApp.cpp and its views on the box. Loaded before app.js, which starts it.

let meet = {phase: "idle", seconds: 0, level: 0, error: "", waiting: 0, sending: false};
let fresh = null;     // written down, and nobody has looked at it yet
let topic = null;     // the meeting that is being talked about
const HOLD_MS = 2000;
const STATES = {here: "window", sending: "cloud", arriving: "cloud", waiting: "pause", writing: "pen", failed: "info", silent: "mute", names: "ok", ready: "ok"};
const COLORS = {failed: "bad", names: "warn", ready: "good"};

const length = s => (s < 3600 ? [Math.floor(s / 60)] : [Math.floor(s / 3600), String(Math.floor(s / 60) % 60).padStart(2, "0")]).concat(String(s % 60).padStart(2, "0")).join(":");

function when(m) {
  if (!m.t) return L.noDate;
  const at = new Date(m.t * 1000), part = how => at.toLocaleString(document.documentElement.lang, how);
  return `${part({weekday: "short", day: "numeric", month: "short"}).replace(".,", ",")}  ${part({hour: "2-digit", minute: "2-digit", hour12: false})}`;
}

function condition(m) {
  const said = L.meetingStates[m.state] || L.meetingStates.ready;
  return m.state !== "names" || m.days < 0 || m.days > 3 ? said : `${said}, ${m.days < 2 ? L.soundToday : L.soundDays.replace("%", m.days)}`;
}

// ---------------------------------------------------------------- apps

function apps() {
  const tile = (symbol, i, name, status, open) => el("button", {className: "app", onclick: open}, square(symbol, i), line("name", name), line("detail", status));
  draw("", close, el("div", {className: "apps"}, tile("mic", 1, L.meeting, meet.phase === "idle" ? L.meetingHint : L.running, () => go(recorder)),
    tile("pen", 2, L.dictations, L.dictationsHint, () => go(dictations))),
    el("button", {className: "dots", ariaLabel: L.back, onclick: close}, el("i"), el("i", {className: "here"})));
}

function open_page(to, ...with_) {
  $("settings").hidden = false;
  go(to, ...with_);
}

// ---------------------------------------------------------------- recording

/// The same for everything that listens: time, level, a big button, what to know, and the way to the list.
function big_button(push, all, open, ring = "") {
  return el("div", {id: "meet"}, line("time", ""), el("div", {id: "loud"}, el("i")), ring, push, line("say", ""), el("button", {className: "all", textContent: all, onclick: open}));
}

function recorder() {
  const ring = circles(212, [[null, "--off", 212, 10]]);
  ring.id = "hold";
  const fill = ring.firstChild.cloneNode();
  for (const [k, v] of Object.entries({pathLength: 1, "stroke-dasharray": 1, class: "fill", style: ""})) fill.setAttribute(k, v);
  ring.append(fill);
  const push = el("button", {id: "push"}, el("i"), el("span"));
  let timer = 0, sent = false;
  const release = () => { clearTimeout(timer); ring.classList.remove("held"); };
  push.onpointerdown = () => {
    sent = false;
    if (meet.phase !== "recording") return;
    ring.classList.add("held");
    timer = setTimeout(() => { release(); sent = true; invoke("record", {on: false}); }, HOLD_MS);
  };
  push.onpointerup = push.onpointerleave = release;
  push.onclick = () => { if (meet.phase === "idle" && !sent) invoke("record", {on: true}); };   // letting go must not start the next one
  draw("", () => go(apps), big_button(push, L.recordings, () => go(recordings), ring));
  recorder_show();
}

function recorder_show() {
  const box = $("meet"), {phase, seconds, error} = meet, find = what => box.querySelector(what);
  if (!box) return;
  const saved = phase === "idle" && !error && seconds;
  box.className = phase;
  $("title").textContent = phase !== "idle" ? L.recording : saved ? L.saved : L.meeting;
  find(".time").textContent = phase !== "idle" || seconds ? length(seconds) : "";
  $("loud").firstChild.style.width = meet.level * 100 + "%";
  find("#push span").textContent = phase === "saving" ? "…" : phase === "recording" ? L.stop : L.start;
  find(".say").textContent = phase === "recording" ? L.holdToStop : phase === "saving" ? L.saving : error ? L.errors[error].replace("\n", ". ")
    : !saved ? L.records : meet.sending ? L.onItsWay : meet.waiting ? L.staysHere : L.isThere;
  find(".say").classList.toggle("bad", !!error && phase === "idle");
}

// ---------------------------------------------------------------- the list, and one of them

let listing = null;   // what the server said last

async function look() {
  const here = page, news = await invoke("meetings");
  listing = news || {online: false, meetings: []};
  if (page === here && page?.fresh) page.fresh();
}
setInterval(() => { if (page?.fresh && !document.hidden) look(); }, 5000);

function recordings() {
  const show = () => {
    const at = $("page").scrollTop, all = listing?.meetings || [];
    draw(L.recordings, () => go(recorder), ...all.map((m, i) => {
      const state = line(`detail ${COLORS[m.state] || ""}`, condition(m)), title = m.title || when(m);
      if (m.title && !(m.state === "names" && m.days >= 0 && m.days <= 3)) state.prepend(el("span", {}, when(m) + " · "));
      return item(title, {icon: square(STATES[m.state] || "ok", i), detail: state, end: el("span", {className: "long", textContent: m.s ? length(m.s) : ""}), onclick: () => go(one, m)});
    }), line("note middle", !listing ? L.moment : !listing.online ? L.oldList : all.length ? "" : L.noRecordings));
    $("page").scrollTop = at;
  };
  page = Object.assign(() => recordings(), {fresh: show});
  show();
  look();
}

function one(m, back = () => go(recordings)) {
  const show = () => {
    if (listing) {
      const now = listing.meetings.find(x => x.id === m.id);
      if (!now && listing.online) return go(recordings);   // it has just been deleted
      m = now || m;
    }
    const online = !listing || listing.online, empty = m.state === "silent" || m.state === "failed", talk = online && (empty || m.state === "names" || m.state === "ready");
    draw("", back, el("div", {id: "one"}, el("div", {}, line("what", m.title || L.meeting), line("", [when(m), m.s && length(m.s)].filter(Boolean).join("  ·  ")), line(COLORS[m.state] || "", condition(m))),
      talk && el("button", {className: "talk", onclick: () => talk_about(m)}, symbol("mic"), L.talkAbout),
      line("small", talk ? (empty ? L.nothingToRead : L.talkHint) : online ? "" : L.onlyOnline)));
  };
  page = Object.assign(() => one(m, back), {fresh: show});
  listing = null;
  show();
  look();
}

function talk_about(m) {
  topic = m;
  invoke("about", {what: "meetings:" + m.id});
  close();
}

/// The conversation is over: back to what it was about.
function leave() {
  const m = topic;
  topic = null;
  invoke("about", {what: null});
  if (m) open_page(one, m);
}

// ---------------------------------------------------------------- news

function look_at_news() {
  if (!fresh || document.hidden || view.state !== "ready" || meet.phase !== "idle" || !($("settings").hidden || page === recorder)) return;
  const m = fresh;
  fresh = null;
  open_page(one, m, close);
}

function start_meetings() {
  const show_meet = v => {
    const other = v.phase !== meet.phase;
    meet = v;
    recorder_show();
    $("rec").lastChild.textContent = length(v.seconds);
    if (other) {
      show(view);
      if (page === apps) apps();
    }
  };
  listen("meeting", e => show_meet(e.payload));
  invoke("meeting").then(show_meet);
  listen("news", e => {
    const hour = new Date().getHours();
    if (hour >= 8 && hour < 22 && meet.phase === "idle") act("gong");
    fresh = e.payload;
    look_at_news();
  });
  document.addEventListener("visibilitychange", look_at_news);
  $("more").onclick = $("dots").onclick = () => open_page(apps);
  $("rec").onclick = () => open_page(recorder);
  $("leave").onclick = home_again;
  start_dictations();
  let turned = 0;   // two fingers to the side, as on the box with one
  addEventListener("wheel", e => {
    if (Math.abs(e.deltaX) < 25 || Math.abs(e.deltaX) < Math.abs(e.deltaY) || Date.now() - turned < 600) return;
    turned = Date.now();
    if (e.deltaX > 0 && $("settings").hidden && look_of(view) === "button") open_page(apps);
    else if (e.deltaX < 0 && page === apps) close();
  }, {passive: true});
}
