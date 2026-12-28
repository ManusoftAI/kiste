"use strict";
// What was dictated in the last days, to read and copy.

let texts = null, open_text = "", copied = "", was_writing = false;

/// With every news of the engine: a new one belongs into the list.
function dictation_show() {
  const writing = view.state === "writing";
  if (was_writing && !writing && page?.texts) read_texts();
  was_writing = writing;
}

// ---------------------------------------------------------------- the list

function dictated() {
  page = Object.assign(() => dictated(), {texts: show_texts});
  draw(L.dictations, close, el("div", {id: "texts"}));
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
