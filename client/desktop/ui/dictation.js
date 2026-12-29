"use strict";
// What was dictated in the last days, to read, copy and insert again.

let texts = null, open_text = "", to_delete = "", done_with = null, was_writing = false;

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
  const button = (d, name, label, onclick, more = {}) => el("button", {title: label, ariaLabel: label, onclick, ...more}, symbol(name));
  box.replaceChildren(...(all || []).map(d => {
    const more = d.id === open_text, told = d.id === done_with?.id && done_with.what, sure = d.id === to_delete;
    return el("div", {className: more ? "text more" : "text"}, el("p", {className: "said", textContent: d.text, onclick: () => { open_text = more ? "" : d.id; show_texts(); }}),
      el("footer", {}, line(told ? done_with.bad ? "detail bad" : "detail good" : "detail", told || when(d)),
        button(d, "copy", L.copy, async () => { if (!await invoke("copy", {text: d.text})) await navigator.clipboard?.writeText(d.text); tell_text(d, L.copied); }),
        button(d, "insert", view.to ? `${L.insert}: ${view.to}` : L.insert, () => insert_text(d, view.to)),
        sure ? el("button", {className: "sure", textContent: L.sure, onclick: async () => { await invoke("forget_dictation", {id: d.id}); read_texts(); }})
          : button(d, "trash", L.remove_, () => { to_delete = d.id; show_texts(); setTimeout(() => { if (to_delete === d.id) { to_delete = ""; show_texts(); } }, 3000); })));
  }), line("note middle", !texts ? L.moment : !all ? L.oldServer : all.length ? L.keptDays.replace("%", texts.days) : L.noDictations));
}

/// Where a new one would go, too.
async function insert_text(d, to) {
  if (to) {
    const fine = await invoke("insert_there", {id: d.id, to});
    tell_text(d, `${fine ? L.inserted : L.notInserted}: ${to}`, !fine);
  } else tell_text(d, await invoke("insert", {text: d.text}) ? L.inserted : L.onlyCopied);
}

/// What has become of it stands where the date was, for a moment.
function tell_text(d, what, bad) {
  const now = done_with = {id: d.id, what, bad};
  show_texts();
  setTimeout(() => { if (done_with === now) { done_with = null; show_texts(); } }, 2500);
}
