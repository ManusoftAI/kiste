"use strict";
// What was dictated in the last days. While this page is open, everything that is said is a dictation, with both keys.

let texts = null, open_text = "", copied = "", asked_mode = false, was_writing = false;

function dictate_here() {
  const on = !!page?.texts;
  if (on === asked_mode) return;
  asked_mode = on;
  invoke("dictates", {on});
  if (!on) act("home");   // the last one does not wait on the start screen
}

function dictations() {
  const push = el("button", {id: "note", onpointerdown: press}, symbol("mic"), el("div", {}, line("name", ""), line("detail", ""), el("div", {className: "meter"}, el("i"))));
  page = Object.assign(() => dictations(), {texts: show_texts});
  draw(L.dictations, () => go(apps), push, el("div", {id: "texts"}));
  dictation_show();
  show_texts();
  read_texts();
}

async function read_texts() {
  const news = await invoke("dictations");
  const same = JSON.stringify(news) === JSON.stringify(texts);
  texts = news || {dictations: null};
  if (!same || !news) page?.texts?.();
}
setInterval(() => { if (page?.texts && !document.hidden) read_texts(); }, 5000);

function show_texts() {
  const box = $("texts");
  if (!box) return;
  const all = texts?.dictations;
  box.replaceChildren(...(all || []).map(d => {
    const more = d.id === open_text;
    const row = el("div", {className: more ? "text more" : "text", role: "button", tabIndex: 0, onclick: () => copy_text(d)}, line("said", d.text),
      line(d.id === copied ? "detail good" : "detail", d.id === copied ? L.copied : when(d)));
    if (more) row.append(el("button", {className: "bad", textContent: L.remove_, onclick: async e => {
      e.stopPropagation();
      await invoke("forget_dictation", {id: d.id});
      read_texts();
    }}));
    return row;
  }), line("note middle", !texts ? L.moment : !all ? L.oldServer : all.length ? L.keptDays.replace("%", texts.days) : L.noDictations));
}

async function copy_text(d) {
  if (!await invoke("copy", {text: d.text})) await navigator.clipboard?.writeText(d.text);
  open_text = copied = d.id;
  show_texts();
  setTimeout(() => { if (copied === d.id) { copied = ""; show_texts(); } }, 2000);
}

/// The button at the top, with every news of the engine.
function dictation_show() {
  const writing = view.state === "writing";
  if (was_writing && !writing && page?.texts) read_texts();
  was_writing = writing;
  const push = $("note");
  if (!push) return;
  const listening = view.state === "listening", error = view.error && view.error !== "copied" ? L.errors[view.error] || L.errors.refused : "";
  push.className = listening ? "on" : "";
  push.querySelector(".name").textContent = listening ? `${Math.floor(view.seconds / 60)}:${String(view.seconds % 60).padStart(2, "0")}` : writing ? L.writing : L.dictateHere;
  push.querySelector(".detail").textContent = listening ? (view.latched ? L.sendIt : "") : error ? error.replace("\n", ". ") : view.error === "copied" ? L.copied : L.dictateNote;
  push.querySelector(".detail").classList.toggle("bad", !!error);
  push.querySelector(".meter i").style.width = (listening ? view.level * 100 : 0) + "%";
}

/// Asked for by voice, as in `do` of docs/protocol.md.
function do_it(what) {
  if (what === "meeting.start") open_page(recorder);
  else if (what === "open.meetings") open_page(recordings);
  else if (what === "open.dictations") open_page(dictations);
  else if (what === "open.settings") settings();
  else if (what === "open.home") { close(); home_again(); }
  else if (what.startsWith("server.")) load();
}

function start_dictations() {
  listen("do", e => do_it(e.payload));
  listen("hidden", () => { if (page?.texts) close(); });   // nobody would know that both keys still dictate
}
