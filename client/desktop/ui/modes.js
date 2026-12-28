"use strict";
// One screen for everything that is said, with a switch for what becomes of it: an answer, a text, or a recording of a meeting.
// Each has its list of what was before.

const MODES = {ask: {icon: "mic", list: talks}, dictation: {icon: "pen", list: dictated}, meeting: {icon: "mic", list: recordings}};
let mode = "ask";

/// In dictation both keys dictate, whatever the window shows, until it is closed.
function set_mode(to) {
  if (to === mode) return show(view);
  if (mode === "dictation" || to === "dictation") invoke("dictates", {on: to === "dictation"});
  mode = to;
  act("home");   // the last text or answer does not wait in the next one
  draw_modes();
  show(view);
}

function draw_modes() {
  const names = Object.keys(MODES);
  names.forEach((name, i) => {
    const b = $("modes").children[i];
    b.textContent = L.modes[name];
    b.ariaChecked = name === mode;
    b.onclick = () => set_mode(name);
  });
  icon("ball", MODES[mode].icon);
  $("list").textContent = L.lists[mode];
  $("list").onclick = () => open_page(MODES[mode].list);
}

/// What stands below the button.
function in_frame(v) {
  if (mode === "meeting") return meeting_hint();
  if (mode === "ask") return L.readyHint;
  return v.error === "copied" ? L.errors.copied.replace("\n", ". ") : v.state === "done" && v.answer.length ? v.answer.join(" ") : L.dictateNote;
}

// ---------------------------------------------------------------- conversations

let all_talks = null, one_talk = null;

function talks() {
  const now = page = () => talks();
  const row = (c, i) => {
    const e = item(c.title, {icon: square(c.on ? "ok" : "chat", i), detail: line(c.on ? "detail good" : "detail", `${when(c)} · ${c.n === 1 ? L.oneQuestion : L.questions.replace("%", c.n)}`), onclick: () => go(talk, c)});
    e.querySelector(".name").classList.add("asked");
    return e;
  };
  const show = () => draw(L.lists.ask, close, ...(all_talks?.conversations || []).map(row),
    line("note middle", !all_talks ? L.moment : !all_talks.conversations ? L.oldServer : all_talks.conversations.length ? "" : L.noTalks));
  show();
  invoke("conversations").then(news => {
    all_talks = news || {conversations: null};
    if (page === now) show();
  });
}

function talk(c) {
  const now = page = () => talk(c);
  one_talk = null;
  const show = () => draw(when(c), () => go(talks), ...(one_talk?.turns || []).map(t => el("div", {className: "turn"}, line("asked", t.question), line("answered", t.answer))),
    one_talk?.turns ? el("button", {className: "on-with", onclick: () => go_on(c)}, symbol("mic"), L.goOn) : line("note middle", one_talk ? L.oldServer : L.moment));
  show();
  invoke("conversation", {id: c.id}).then(news => {
    if (page !== now) return;
    one_talk = news || {turns: null};
    show();
    $("page").scrollTop = $("page").scrollHeight;   // the newest is what one goes on with
  });
}

/// The next question belongs to it, and it listens at once, as with a meeting.
async function go_on(c) {
  if (!await invoke("go_on", {id: c.id})) return go(talks);
  close();
  set_mode("ask");
  if (view.new) act("new");   // it was to be a new one
  act("down");
  act("up");
}

// ---------------------------------------------------------------- by voice, as in `do` of docs/protocol.md

function do_it(what) {
  if (what === "meeting.start") { close(); set_mode("meeting"); }
  else if (what === "open.meetings") { set_mode("meeting"); open_page(recordings); }
  else if (what === "open.dictations") { set_mode("dictation"); open_page(dictated); }
  else if (what === "open.settings") settings();
  else if (what === "open.home") { close(); set_mode("ask"); home_again(); }
  else if (what.startsWith("server.")) load();
}

function start_modes() {
  draw_modes();
  $("rec").onclick = () => set_mode("meeting");
  listen("do", e => do_it(e.payload));
  listen("hidden", () => { if (mode === "dictation") set_mode("ask"); });   // nobody would know that both keys still dictate
  // A click leaves the keyboard with the other program. Who writes here or copies something needs it
  addEventListener("focusin", e => { if (e.target.tagName === "INPUT") invoke("typing"); });
  addEventListener("pointerup", () => { if (getSelection().toString()) invoke("typing"); });
  let turned = 0;   // two fingers to the side: the next one
  addEventListener("wheel", e => {
    if (Math.abs(e.deltaX) < 25 || Math.abs(e.deltaX) < Math.abs(e.deltaY) || Date.now() - turned < 600) return;
    turned = Date.now();
    const names = Object.keys(MODES), to = names[names.indexOf(mode) + Math.sign(e.deltaX)];
    if (to && $("settings").hidden && $("talk").classList.contains("frame")) set_mode(to);
  }, {passive: true});
}
