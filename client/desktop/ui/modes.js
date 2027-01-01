"use strict";
// One screen for everything that is said, and a switch for what becomes of it: an answer, a text, a recording of a meeting, or an answer for a child.
// Each has its list of what was before.

const MODES = {ask: {icon: "mic", list: talks}, dictation: {icon: "pen", list: dictated}, meeting: {icon: "people", list: recordings}, kids: {icon: "smile", list: talks}};
const TABS = ["ask", "dictation", "meeting"], KINDS = ["ask", "kids"];
let mode = "ask", choosing = false, drawn = "";

/// Only the button in the window becomes another one, the two keys always do the same. In the kids mode everybody is a child, until it is closed.
function set_mode(to) {
  if (to === mode) return show(view);
  for (const [name, command] of [["dictation", "dictates"], ["kids", "kids"]]) if (mode === name || to === name) invoke(command, {on: to === name});
  mode = to;
  choosing = false;
  read_from = null;
  act("home");   // the last text or answer does not wait in the next one
  draw_modes();
  show(view);
  look_for_others();
}

/// What is behind the chosen one of the switch, a second click on it opens that: the ways to ask, or the computers a dictation can go to.
function choices() {
  if (KINDS.includes(mode)) return KINDS.map(name => ({look: name, icon: MODES[name].icon, name: L.modes[name], on: name === mode, pick: () => set_mode(name)}));
  if (mode !== "dictation" || !(view.to || others?.length)) return [];
  const all = ["", ...(others || [])];
  if (view.to && !all.includes(view.to)) all.push(view.to);
  return all.map(to => ({look: mode, icon: to ? "keyboard" : "pen", name: !to ? L.goesHere : missing(to) ? L.goesNot.replace("%", to) : to, on: to === (view.to || ""),
    pick: () => { invoke("dictate_to", {name: to}); show(view); }}));
}

function draw_modes() {
  const all = choices(), now = JSON.stringify([mode, all]);
  if (now === drawn) return;   // a button that is replaced while it is pressed is not clicked
  drawn = now;
  $("modes").replaceChildren(...TABS.map(tab => {
    const here = tab === "ask" ? KINDS.includes(mode) : tab === mode;
    return el("button", {ariaChecked: here, onclick: () => { if (here && all.length) choose_kind(!choosing); else set_mode(tab); }}, L.modes[here ? mode : tab], here && all.length && symbol("more"));
  }));
  $("kinds").className = $("kinds").classList.contains("on") ? `on ${mode}` : mode;
  $("kinds").replaceChildren(...all.map(c => el("button", {className: c.look, ariaChecked: c.on, onclick: () => { choosing = false; c.pick(); }},
    el("span", {}, symbol(c.icon)), el("b", {textContent: c.name}))));
  if (!all.length) choosing = false;
  icon("ball", MODES[mode].icon);
  $("list").onclick = () => open_page(MODES[mode].list);
}

function choose_kind(on) {
  choosing = on;
  show(view);
}

/// What stands below the buttons: only news, not how to use them.
function in_frame(v) {
  if (mode === "meeting") return meeting_hint();
  return mode === "dictation" && ["copied", "unchanged", "absent"].includes(v.error) ? wrong(v).replace("\n", ". ") : "";
}

/// Does the button in the window dictate? Not below the answer to a question, which the other key can ask at any time.
const writes = v => mode === "dictation" && !v.about && look_of(v) === "button";

// ---------------------------------------------------------------- where a dictation goes: here, or to another computer, as on the box

let others = null;   // the computers that wait for a text, null: nobody knows yet

async function look_for_others(afresh) {
  if (afresh) others = null;
  if (mode !== "dictation" || document.hidden) return;
  const news = await invoke("computers");
  if (JSON.stringify(news) === JSON.stringify(others)) return;
  others = news;
  show(view);
}

const missing = to => !!to && !!others && !others.includes(to);

/// What was just dictated stands on the button for the list, unless there is something else to say about it.
const last_text = v => mode === "dictation" && v.state === "done" && !v.question && !v.error && !missing(v.to) ? v.answer.join(" ") : "";

/// The name of the other computer is on the big button, and below that is only one thing: the list, or the last text, which leads there, too.
function draw_dictation(v) {
  const text = last_text(v), list = $("list"), gone = mode === "dictation" && !v.error && missing(v.to) ? L.goesNot.replace("%", v.to) : "", says = (text || L.lists[mode]) + gone;
  $("ball").querySelector("b").textContent = mode === "dictation" && $("talk").classList.contains("frame") ? v.to || "" : "";
  if (list.textContent !== says) list.replaceChildren(...[el("span", {textContent: text || L.lists[mode]}), symbol("more"), gone && el("b", {textContent: gone})].filter(Boolean));
  list.classList.toggle("news", !!gone);
  list.classList.toggle("last", !!text);
  list.ariaLabel = text ? `${L.lists[mode]}: ${text}` : says;
}

// ---------------------------------------------------------------- conversations

let all_talks = null, one_talk = null, read_from = null;   // read_from: the conversation whose answer is being read out again, and how far it was scrolled

function talks() {
  const now = page = () => talks();
  const row = (c, i) => {
    const e = item(c.summary || c.title, {icon: square(c.on ? "ok" : "chat", i), detail: line(c.on ? "detail good" : "detail", `${when(c)} · ${c.n === 1 ? L.oneQuestion : L.questions.replace("%", c.n)}`), onclick: () => go(talk, c)});
    e.querySelector(".name").classList.add("asked");
    return e;
  };
  const show = () => draw(L.lists[mode], close, ...(all_talks?.conversations || []).map(row),
    line("note middle", !all_talks ? L.moment : !all_talks.conversations ? L.oldServer : all_talks.conversations.length ? "" : L.noTalks));
  const kids = mode === "kids", look = async () => {
    const news = await invoke("conversations", {kids}) || {conversations: null};
    if (page !== now) return;
    if (JSON.stringify(news) !== JSON.stringify(all_talks) || !now.shown) {
      const at = $("page").scrollTop;
      all_talks = news;
      now.shown = true;
      show();
      $("page").scrollTop = at;
    }
    setTimeout(look, 5000);   // what they were about may still be written
  };
  all_talks = null;
  show();
  look();
}

function talk(c, at) {
  const now = page = () => talk(c), kids = mode === "kids";
  one_talk = null;
  const show = () => draw(when(c), () => go(talks), ...(one_talk?.turns || []).map(t => el("div", {className: "turn"}, el("div", {}, line("asked", t.question), t.job && el("button", {ariaLabel: L.readAgain, title: L.readAgain, onclick: () => read_again(c, t.job)}, symbol("play"))), line("answered", t.answer))),
    one_talk?.turns ? el("button", {className: "on-with", onclick: () => go_on(c)}, symbol("mic"), L.goOn) : line("note middle", one_talk ? L.oldServer : L.moment));
  show();
  invoke("conversation", {id: c.id, kids}).then(news => {
    if (page !== now) return;
    one_talk = news || {turns: null};
    show();
    $("page").scrollTop = at ?? $("page").scrollHeight;   // the newest is what one goes on with
  });
}

/// Word for word as it was, nobody is asked for it. The arrow of the answer leads back to the conversation.
function read_again(c, job) {
  read_from = [c, $("page").scrollTop];
  close();
  invoke("read_again", {job});
}

/// The next question belongs to it, and it listens at once, as with a meeting.
async function go_on(c) {
  if (!await invoke("go_on", {id: c.id, kids: mode === "kids"})) return go(talks);
  close();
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
  setInterval(look_for_others, 3000);
  listen("do", e => do_it(e.payload));
  listen("hidden", () => { choosing = false; if (mode === "dictation" || mode === "kids") set_mode("ask"); });   // nobody sees the list any more, or who is answered
  // A click leaves the keyboard with the other program. Only who writes here needs it
  let has_keys = false;
  const look_at_keys = how => {
    const on = !!wanted || document.activeElement?.tagName === "INPUT";
    if (on && how === "focusout") return;   // somebody went to another program: on Windows the field says so too, and keeps its cursor
    if (on !== has_keys && !phone) invoke("typing", {on});
    has_keys = on;
  };
  addEventListener("blur", () => { has_keys = false; });
  for (const what of ["focusin", "focusout", "click"]) addEventListener(what, () => setTimeout(look_at_keys, 50, what));
  addEventListener("pointerdown", e => { if (choosing && !e.target.closest("#kinds, #modes")) { choose_kind(false); e.stopPropagation(); } }, true);
  addEventListener("keydown", e => { if (choosing && e.key === "Escape") { choose_kind(false); e.stopImmediatePropagation(); } }, true);
  let turned = 0;   // two fingers to the side: the next one
  addEventListener("wheel", e => {
    if (Math.abs(e.deltaX) < 25 || Math.abs(e.deltaX) < Math.abs(e.deltaY) || Date.now() - turned < 600) return;
    turned = Date.now();
    const to = TABS[TABS.indexOf(KINDS.includes(mode) ? "ask" : mode) + Math.sign(e.deltaX)];
    if (to && $("settings").hidden && $("talk").classList.contains("frame")) set_mode(to);
  }, {passive: true});
}
