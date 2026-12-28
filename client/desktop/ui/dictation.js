"use strict";
// What was dictated in the last days. While this page is open, everything that is said is a dictation, with both keys.

let texts = null, open_text = "", copied = "", asked_mode = false, was_writing = false;

function dictate_here() {
  const on = !!page?.dictates;
  if (on === asked_mode) return;
  asked_mode = on;
  invoke("dictates", {on});
  if (!on) act("home");   // the last one does not wait on the start screen
}

function dictations() {
  page = Object.assign(() => dictations(), {dictates: true});
  draw(L.dictations, () => go(apps), big_button(el("button", {id: "push", onpointerdown: press}, el("i"), el("span")), L.lastDays, () => go(dictated)));
  dictation_show();
}

/// With every news of the engine.
function dictation_show() {
  const {state, seconds, error, answer} = view, writing = state === "writing", listening = state === "listening";
  if (was_writing && !writing && page?.texts) read_texts();
  was_writing = writing;
  const box = page?.dictates && $("meet");
  if (!box) return;
  const find = what => box.querySelector(what), wrong = error && error !== "copied" && !listening && !writing;
  box.className = "words " + (listening ? "recording" : writing ? "saving" : "idle");
  find(".time").textContent = listening ? length(seconds) : "";
  $("loud").firstChild.style.width = (listening ? view.level * 100 : 0) + "%";
  find("#push span").textContent = listening ? L.stop : writing ? "…" : L.dictateHere;
  find(".say").textContent = writing ? L.writing : listening ? "" : wrong ? (L.errors[error] || L.errors.refused).replace("\n", ". ") : answer.length ? answer.join(" ") : L.dictateNote;
  find(".say").classList.toggle("bad", !!wrong);
}

// ---------------------------------------------------------------- the list

function dictated() {
  page = Object.assign(() => dictated(), {dictates: true, texts: show_texts});
  draw(L.dictations, () => go(dictations), el("div", {id: "texts"}));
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
  listen("hidden", () => { if (page?.dictates) close(); });   // nobody would know that both keys still dictate
}
