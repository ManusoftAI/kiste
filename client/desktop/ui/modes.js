"use strict";
// One screen for everything that is said, and a switch for what becomes of it: an answer, a text, a recording of a meeting, or an answer for a child.
// Each has its list of what was before.

const MODES = {ask: {icon: "mic", list: talks}, dictation: {icon: "pen", list: dictated}, meeting: {icon: "people", list: recordings}, kids: {icon: "smile", list: talks}};
const TABS = ["ask", "dictation", "meeting"], KINDS = ["ask", "kids"];   // the first one has several: another way to ask belongs there
let mode = "ask", choosing = false;

/// In dictation both keys dictate, whatever the window shows, and in the kids mode everybody is a child, until it is closed.
function set_mode(to) {
  if (to === mode) return show(view);
  for (const [name, command] of [["dictation", "dictates"], ["kids", "kids"]]) if (mode === name || to === name) invoke(command, {on: to === name});
  mode = to;
  choosing = false;
  act("home");   // the last text or answer does not wait in the next one
  draw_modes();
  show(view);
  look_for_others();
}

function draw_modes() {
  $("modes").replaceChildren(...TABS.map(tab => {
    const several = tab === "ask", here = several ? KINDS.includes(mode) : tab === mode, name = several && here ? mode : tab;
    return el("button", {ariaChecked: here, onclick: () => { if (several && here) choose_kind(!choosing); else set_mode(tab); }}, L.modes[name], several && here && symbol("more"));
  }));
  $("kinds").replaceChildren(...KINDS.map(name => el("button", {className: name, ariaChecked: name === mode, onclick: () => { choosing = false; set_mode(name); }},
    el("span", {}, symbol(MODES[name].icon)), L.modes[name])));
  icon("ball", MODES[mode].icon);
  $("list").textContent = L.lists[mode];
  $("list").onclick = () => open_page(MODES[mode].list);
}

function choose_kind(on) {
  choosing = on;
  show(view);
}

/// What stands below the button.
function in_frame(v) {
  if (mode === "meeting") return meeting_hint();
  if (mode === "ask") return L.readyHint;
  if (mode === "kids") return L.kidsNote;
  return ["copied", "absent"].includes(v.error) ? wrong(v).replace("\n", ". ") : v.state === "done" && v.answer.length ? v.answer.join(" ") : L.dictateNote;
}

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

const several = v => mode === "dictation" && !!(v.to || others?.length);

function draw_goes(v) {
  const missing = !!v.to && !!others && !others.includes(v.to);
  $("list").classList.toggle("two", several(v));
  $("goes").classList.toggle("bad", missing);
  $("goes").lastChild.textContent = !v.to ? L.goesHere : missing ? L.goesNot.replace("%", v.to) : v.to;
}

/// The next one, and after the last one here again.
function next_computer() {
  const all = ["", ...(others || [])];
  invoke("dictate_to", {name: all[(all.indexOf(view.to) + 1) % all.length]});
}

// ---------------------------------------------------------------- conversations

let all_talks = null, one_talk = null;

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

function talk(c) {
  const now = page = () => talk(c), kids = mode === "kids";
  one_talk = null;
  const show = () => draw(when(c), () => go(talks), ...(one_talk?.turns || []).map(t => el("div", {className: "turn"}, line("asked", t.question), line("answered", t.answer))),
    one_talk?.turns ? el("button", {className: "on-with", onclick: () => go_on(c)}, symbol("mic"), L.goOn) : line("note middle", one_talk ? L.oldServer : L.moment));
  show();
  invoke("conversation", {id: c.id, kids}).then(news => {
    if (page !== now) return;
    one_talk = news || {turns: null};
    show();
    $("page").scrollTop = $("page").scrollHeight;   // the newest is what one goes on with
  });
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
  $("goes").onclick = next_computer;
  setInterval(look_for_others, 3000);
  listen("do", e => do_it(e.payload));
  listen("hidden", () => { choosing = false; if (mode === "dictation" || mode === "kids") set_mode("ask"); });   // nobody would know what the keys do
  // A click leaves the keyboard with the other program. Only who writes here needs it
  let has_keys = false;
  const look_at_keys = () => {
    const on = !!wanted || document.activeElement?.tagName === "INPUT";
    if (on !== has_keys) invoke("typing", {on});
    has_keys = on;
  };
  addEventListener("blur", () => { has_keys = false; });
  for (const what of ["focusin", "focusout", "click"]) addEventListener(what, () => setTimeout(look_at_keys, 50));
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
