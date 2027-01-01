// The window of the app (client/desktop/ui) in a real browser; the engine behind it only pretends. SHOT=<folder> keeps pictures.
import {chromium} from "./counted.mjs";
import {strict as assert} from "node:assert";
const SHOT = process.env.SHOT, b = await chromium.launch();
const base = {state: "ready", dictation: false, latched: false, paused: false, muted: false, new: false, about: "", seconds: 0, level: 0, question: "", answer: [], read: 0, error: "", detail: "", unsent: false, to: ""};
const q = "Habe ich das Gartenhaus je fertig gebaut?", a = "In deiner Notiz vom März steht: dieses Wochenende, ganz sicher.";
const LOOKS = {
  ready: {}, listen: {state: "listening", latched: true, seconds: 3, level: .6}, think: {state: "thinking", question: q},
  speak: {state: "speaking", question: q, answer: [a, "In denen vom April, Mai und Juni auch."], level: .5},
  more: {state: "thinking", question: q, answer: [a]}, done: {state: "done", question: q, answer: [a, a, a, a, a]}, silent: {state: "error", error: "silent"}, unsent: {state: "error", error: "unreachable", unsent: true},
  setup: {state: "error", error: "setup"}, muted: {muted: true, new: true}, sending: {state: "sending"},
  dictate: {state: "listening", dictation: true, latched: true, seconds: 3, level: .6}, writing: {state: "writing"}, copied: {state: "done", answer: [a], error: "copied"},
  absent: {state: "done", answer: [a], error: "absent", detail: "Windows"}, dictate_to: {state: "listening", dictation: true, to: "Windows", latched: true, seconds: 3},
  access: {state: "error", error: "access"}, system: {state: "error", error: "system"}, old: {state: "error", error: "old", unsent: true},
};

function pretend(base) {   // runs in the page: what main.rs does
  window.calls = [];
  const q0 = "Habe ich das Gartenhaus je fertig gebaut?";
  const heard = {};
  const servers = [{name: "", place: "home", url: "http://10.0.0.5:10041"}, {name: "", place: "work", url: "http://127.0.0.1:10041"}];
  let active = 0;
  const p = {shortcut: "Control+Alt+KeyK", dictate: "Control+Alt+KeyD", correct: true, from_box: false, called: "", kind: "mac", autostart: false, on_top: false, to_tray: false, seen: ["com.apple.Terminal", "notes — nano — 80×24", "nano"], version: "0.3.0", devices: {microphone: "a", speaker: null},
    microphones: [["a", "MacBook Pro-Mikrofon"], ["b", "AirPods Pro"]], speakers: [["c", "AirPods Pro"]]};
  const now = Math.floor(Date.now() / 1000), m = (id, state, more) => ({id, state, t: 1798200000 - 90000 * id.length, s: 754, days: 6, title: "", done: false, ...more});
  window.meetings = {online: true, meetings: [m("a", "here", {days: -1}), m("bb", "writing"), m("ccc", "names", {title: "Budget 2027 und die neue Werkstatt", s: 4210, days: 2}), m("dddd", "ready", {title: "Küche"}), m("eeeee", "silent"), m("ffffff", "failed")]};
  const meet = {phase: "idle", seconds: 0, level: 0, error: "", waiting: 0, sending: false};
  window.kept = {days: 7, dictations: [{id: "n", t: now - 60, text: "Hallo Anna, ich komme später."}, {id: "m", t: now - 90000, text: "Der Zaun soll im März neu gestrichen werden, und zwar in Dunkelgrün. ".repeat(5)}, {id: "o", t: now - 200000, text: "Milch"}]};
  window.talks_there = true;
  window.computers = [];
  const does = {
    conversations: ({kids}) => kids ? {conversations: [{id: "k", t: now - 60, n: 2, title: "Warum ist der Himmel blau?", summary: "", on: true}]} : window.talks_there ? {conversations: [{id: "a", t: now - 300, n: 3, title: "Äh, sag mal", summary: "Schneefall morgen in den Bergen, Schneeketten sind ab 800 Metern Pflicht", on: true}, {id: "b", t: now - 90000, n: 1, title: q0, summary: "", on: false}]} : null,
    conversation: ({id}) => ({id, t: now, turns: [{t: now, question: q0, answer: "In deiner Notiz vom März steht: dieses Wochenende, ganz sicher. ".repeat(12), job: "j1"}, {t: now, question: "Und im April?", answer: "Da steht dasselbe noch einmal. ".repeat(9)}]}), go_on: () => true,
    dictations: () => structuredClone(window.kept), copy: () => true, insert: ({text}) => text !== "Milch", computers: () => window.computers && [...window.computers], insert_there: ({id}) => id === "n", call_it: ({name}) => name.toLowerCase().replace(" ", ""), forget_dictation: ({id}) => { window.kept.dictations = window.kept.dictations.filter(d => d.id !== id); return true; },
    meeting: () => meet, meetings: () => structuredClone(window.meetings), record: ({on}) => window.meet(on ? {phase: "recording", seconds: 3725, level: .4} : {phase: "idle", seconds: 3725, sending: true}),
    view: () => base, page: () => structuredClone(p), servers: () => [structuredClone(servers), active], reachable: ({at}) => at !== 1, server_version: () => "0.3.0 (1a2b3c4, 2026-12-28)",
    usage: () => { const t = Math.floor(Date.now() / 1000); return {name: "Claude", updated: t - 130, age_s: 130, error: null, limits: structuredClone(window.limits || [
      {label: "5 Stunden", used: .27, resets_at: t + 8000, window_s: 18000, status: "allowed"}, {label: "Woche", used: .34, resets_at: t + 290000, window_s: 604800, status: "allowed"}])}; },
    use_server: ({at}) => { active = at; }, on_top: ({on}) => { p.on_top = on; }, from_box: ({on}) => p.from_box = on, autostart: ({on}) => on, shortcut: ({keys}) => !keys.includes("KeyX"),
    offered: () => { const given = window.given; window.given = null; return given; },
    remove_server: ({at}) => { servers.splice(at, 1); active = 0; },
    set_server: ({at, name, place, text}) => {
      if (text === "wrong") throw "token";
      if (at === null) active = servers.push({name, place, url: "http://new"}) - 1;
      else Object.assign(servers[at], {name, place});
    },
  };
  window.__TAURI__ = {core: {invoke: async (n, x) => { calls.push([n, x]); return does[n]?.(x); }}, event: {listen: async (n, f) => { heard[n] = v => f({payload: v}); }}};
  window.tell = v => heard.view(v);
  window.voice = v => heard.do(v);
  window.heard_hidden = () => heard.hidden();
  window.meet = v => heard.meeting({...meet, ...v});
  window.news = v => heard.news(v);
  window.offer = v => { window.given = v; heard.offered(); };
}

await Promise.all(["de-DE", "en-US"].map(async locale => {
  const p = await b.newPage({viewport: {width: 480, height: 480}, locale, userAgent: "Mac"}), lang = locale.slice(0, 2);
  p.setDefaultTimeout(3000);
  p.on("pageerror", e => { throw e; });
  p.on("console", m => { if (m.type() === "error") throw Error(m.text()); });
  await p.addInitScript(pretend, base);
  await p.goto("file:///ui/index.html");
  await p.waitForFunction(() => document.getElementById("apps").classList.contains("on"));
  await p.evaluate(() => document.fonts.ready);
  const shot = async name => { if (SHOT) { await p.waitForTimeout(200); await p.screenshot({path: `${SHOT}/${lang}-${name}.png`}); } };
  // Nothing may be cut off at the side, whatever the language. Only the names of devices are, on the tiles
  const fits = async name => {
    assert.deepEqual(await p.evaluate(() => [...document.querySelectorAll("#page *, #title, #hint, #state, #modes button, #kinds button")].filter(e => e.offsetWidth && e.scrollWidth > e.clientWidth + 1 && !e.matches(".tile .detail, .tile, .tile > div, .item:has(.long) .name"))
      .map(e => e.textContent)), [], `${lang} ${name}: too long`);
    await shot(name);
  };
  const calls = async () => (await p.evaluate(() => calls.splice(0).filter(([n]) => n !== "meetings" && !["dictations", "conversations", "conversation", "computers", "drag", "to_the_front"].includes(n)))).map(([n, x]) => n + (x ? " " + JSON.stringify(x) : ""));
  const title = () => p.textContent("#title"), tile = i => p.click(`.tile >> nth=${i}`), row = i => p.click(`.item >> nth=${i}`);

  assert.deepEqual(await p.evaluate(() => { const keys = o => Object.entries(o).flatMap(([k, v]) => typeof v === "object" ? keys(v).map(x => k + "." + x) : k).sort(); return keys(TEXTS.de).filter(k => !keys(TEXTS.en).includes(k)).concat(keys(TEXTS.en).filter(k => !keys(TEXTS.de).includes(k))); }), []);
  for (const [name, v] of Object.entries(LOOKS)) {
    await p.evaluate(v => tell(v), {...base, ...v});
    await fits("0" + name);
  }
  await p.evaluate(v => tell(v), base);
  assert.deepEqual(await p.evaluate(() => [...document.querySelectorAll("button")].filter(b => !b.textContent.trim() && !b.ariaLabel && !["again", "undo", "list", "rec"].includes(b.id)).map(b => b.id || b.className)), [], "a button without a name");

  // The window can be taken at its upper edge and wherever nothing else is, but not by the buttons, nor where a click ends a recording
  const drags = async (x, y, state = "ready", far = 30) => {
    await p.evaluate(v => { tell(v); calls.length = 0; }, {...base, state});
    await p.mouse.move(x, y); await p.mouse.down(); await p.mouse.move(x + far, y, {steps: 3}); await p.mouse.up(); await p.mouse.move(x, y + 40);
    return p.evaluate(() => calls.splice(0).filter(([n]) => n === "drag").map(([, x]) => x.begins));
  };
  for (const [x, y] of [[150, 20], [20, 240], [450, 330]]) assert.deepEqual(await drags(x, y), [true, false, false, false], `at ${x}, ${y}`);
  assert.deepEqual(await drags(150, 20, "listening"), [true, false, false, false]);
  assert.deepEqual([await drags(240, 190), await drags(20, 240, "listening"), await drags(450, 20)], [[], [], []]);
  assert.deepEqual(await drags(20, 240, "ready", 3), [true], "an unsteady hand");
  await p.evaluate(v => tell(v), base);

  // The key: ball, wave, space bar
  await calls();
  await p.mouse.move(240, 190); await p.mouse.down(); await p.evaluate(v => tell(v), {...base, state: "listening"}); await p.mouse.up();
  await p.mouse.click(240, 300);
  await p.keyboard.down("Space"); await p.keyboard.up("Space"); await p.keyboard.press("Escape");
  assert.deepEqual(await calls(), ["down", "up", "down", "up", "down", "up", "stop"].map(what => `act {"what":"${what}"}`));
  // It speaks, more is to come, it is over: three things to tell apart, also when a part is there already
  const middle = async v => { await p.evaluate(v => tell(v), {...base, question: q, answer: [a], ...v}); return p.evaluate(() => [...document.querySelectorAll("#middle > *")].filter(e => getComputedStyle(e).display !== "none").map(e => e.localName).join()); };
  assert.deepEqual([await middle({state: "speaking"}), await middle({state: "thinking"}), await middle({state: "sending"}), await middle({state: "done"})], ["canvas", "span", "span", "svg"]);
  // Back from an answer, by the arrow or Escape. While it is read out there is a pause instead
  for (const [state, what] of [["speaking", "pause"], ["done", "home"]]) {
    await p.evaluate(v => tell(v), {...base, state, answer: ["Yes."]});
    await p.click(state === "done" ? "#leave" : "#pause"); await p.keyboard.press("Escape");
    assert.deepEqual(await calls(), [what, state === "done" ? "home" : "stop"].map(what => `act {"what":"${what}"}`));
  }
  await p.evaluate(v => tell(v), base);

  // The text goes along with the voice, not ahead of it, but whoever scrolls is left alone
  const long = {...base, state: "speaking", question: q, answer: Array(8).fill([a, a, a].join(" "))};
  const reading = async (n, share = 0) => { await p.evaluate(v => tell(v), {...long, read: n + share}); await p.waitForTimeout(700);
    return p.evaluate(([n, share]) => { const t = document.getElementById("text"), e = document.getElementById("answer").children[n]; return [t.scrollTop, (e.offsetTop + e.offsetHeight * share - t.scrollTop) / t.clientHeight]; }, [n, share]); };
  assert.equal((await reading(0))[0], 0, "from the beginning");
  for (const [n, share] of [[1, 0], [1, .9], [2, .5], [4, .3], [7, .95]]) { const [, at] = await reading(n, share); assert(at >= 0 && at < 1, `${lang}: part ${n} ${share} is read at ${at}`); }
  await shot("0long");
  await p.mouse.move(240, 200); await p.mouse.wheel(0, -900); await p.waitForTimeout(300);
  const mine = (await reading(7, .95))[0]; assert.equal(await p.evaluate(() => document.getElementById("text").scrollTop), mine); assert(mine < 500, "scrolled back by hand, and it stays there");
  await p.evaluate(v => tell(v), {...long, state: "done", read: 8}); assert.equal(await p.evaluate(() => document.getElementById("text").scrollTop), mine);
  await p.evaluate(v => tell(v), {...long, state: "speaking", question: "Neu?", answer: ["Kurz.", ...long.answer], muted: true, read: 9}); await p.waitForTimeout(300);
  assert.equal(await p.evaluate(() => document.getElementById("text").scrollTop), 0, "muted, it is read from the beginning");
  await p.evaluate(v => tell(v), base);

  // The quota: a small ring, behind it both, a click asks the vendor again
  await p.waitForFunction(() => document.querySelector("#quota text").textContent === "27"); await calls();
  await p.click("#quota"); await p.waitForFunction(() => document.querySelector("#used")?.textContent === "27 %"); await fits("1quota");
  assert.match(await p.textContent("#side"), /2 min/); assert.match(await p.textContent("#rings footer"), /2 h 13 min/);
  await calls(); await p.click("#rings"); assert((await calls()).includes('usage {"fresh":true}'));
  await p.evaluate(() => { window.limits = [{label: "Month", used: .95, value: "$285", of: "of $300", resets_at: null, window_s: null, status: "allowed"}]; });
  await p.click("#rings"); await p.waitForFunction(() => document.querySelector("#used").textContent === "$285"); await fits("1money");
  await p.evaluate(() => { window.limits = []; });
  await p.click("#rings"); await p.waitForFunction(() => document.querySelector("#used").textContent === ""); await fits("1none");
  await p.click("#back"); await p.waitForSelector("#settings", {state: "hidden"});

  // One screen for all three, with a switch
  const heading = async text => p.waitForFunction(t => document.querySelector("#title").textContent === t, text), to = i => p.click(`#modes button >> nth=${i}`);
  const hint = () => p.textContent("#hint");
  await fits("7ask"); await calls();
  await to(2); await p.waitForSelector(".frame.meeting"); await fits("7meeting"); assert.deepEqual(await calls(), ['act {"what":"home"}']);
  await p.click("#ball"); await p.waitForSelector(".frame.recording"); await fits("7recording");
  assert.deepEqual(await calls(), ['record {"on":true}']);
  await p.click("#ball"); assert.deepEqual(await calls(), [], "a short press does not stop it");
  await p.keyboard.press("Space"); assert.deepEqual(await calls(), [], "nor is it a question");
  await to(0); await p.waitForSelector("#rec.on"); await fits("7running"); await calls();
  await p.click("#rec"); await p.waitForSelector(".frame.recording"); await calls();
  await p.hover("#ball"); await p.mouse.down(); await p.waitForTimeout(1000); await shot("7hold"); await p.waitForSelector(".frame:not(.recording)"); await p.mouse.up();
  assert.deepEqual(await calls(), ['record {"on":false}'], "and letting go does not start the next one"); await fits("7saved");
  await p.evaluate(() => window.meet({error: "disk", seconds: 9})); await p.waitForSelector("#hint.bad"); await fits("7disk");
  await p.click("#list"); await p.waitForSelector(".item"); await fits("7list");
  await row(2); await p.waitForSelector(".talk"); await fits("7one"); await calls();
  await p.click(".talk"); await p.waitForSelector("#settings", {state: "hidden"});
  assert.deepEqual(await calls(), ['about {"what":"meetings:ccc"}']);
  // The conversation about it, and back to its page: by the arrow, or because nothing was said
  for (const end of [() => p.click("#leave"), v => p.evaluate(v => tell(v), {...v, state: "ready"})]) {
    const v = {...base, about: "meetings:ccc"};
    await p.evaluate(v => tell(v), {...v, state: "listening"});
    if (end.length === 0) await p.evaluate(v => tell(v), {...v, state: "done", answer: ["Anna."]});
    await end(v); await p.waitForSelector("#one");
    assert((await calls()).includes('about {"what":null}'));
    await p.evaluate(v => tell(v), base);
    await p.click(".talk"); await calls();
  }
  await p.evaluate(v => tell(v), {...base, about: "meetings:ccc", state: "error", error: "unreachable"}); await fits("7lost");
  await p.click("#leave"); await p.waitForSelector("#one"); await p.evaluate(v => tell(v), base);
  // Deleted by voice: back to the list. Without a server only a note
  await p.evaluate(() => { window.meetings.meetings.splice(2, 1); }); await p.evaluate(() => look()); await p.waitForSelector(".item");
  await p.evaluate(() => { window.meetings = {online: false, meetings: []}; return look(); }); await p.waitForFunction(() => !document.querySelector(".item")); await fits("7offline");
  await p.click("#back"); await p.waitForSelector("#settings", {state: "hidden"});
  // Written down: it opens by itself, but not over something that is in use
  await p.evaluate(() => { window.meet({}); window.meetings = {online: true, meetings: [{id: "x", state: "ready", title: "Neu", t: 1798200000, s: 60, days: 7}]}; });
  await p.click("#open"); await p.waitForSelector(".tile"); await p.evaluate(() => news({id: "x", state: "ready", title: "Neu", t: 1798200000, s: 60, days: 7}));
  assert(await p.isVisible(".tile")); await p.click("#back"); await p.waitForSelector("#one .what"); assert.equal(await p.textContent("#one .what"), "Neu");
  await p.click("#back"); await p.waitForSelector("#settings", {state: "hidden"}); await calls();

  // Dictation: the button is for that, until it is something else again
  await to(1); await p.waitForSelector(".frame.dictation"); await fits("8start");
  assert.deepEqual(await calls(), ['dictates {"on":true}', 'act {"what":"home"}']);
  await p.click("#ball"); assert.deepEqual(await calls(), ['act {"what":"dictate_down"}', 'act {"what":"dictate_up"}']);
  // The key to ask still asks: its answer is no dictation, and the button below it asks, too
  await p.evaluate(v => tell(v), {...base, state: "done", question: "Wie spät ist es?", answer: ["Halb neun."]}); await p.waitForSelector("#answer.on, #text.on"); await fits("8asked");
  assert(await p.isHidden("#list")); await p.click("#middle"); assert.deepEqual(await calls(), ['act {"what":"down"}', 'act {"what":"up"}']);
  await p.evaluate(v => tell(v), {...base, state: "listening", dictation: true, latched: true, seconds: 5, level: .6}); await fits("8listening");
  await p.evaluate(v => tell(v), {...base, state: "writing"}); await fits("8writing");
  await p.evaluate(v => tell(v), {...base, state: "done", answer: ["Der Zaun soll im März neu gestrichen werden, und zwar in Dunkelgrün, bevor die Gäste kommen, also spätestens bis Ostern."]}); await fits("8done");
  const below = () => p.textContent("#list span"), name = () => p.textContent("#ball b"), lists = await p.evaluate(() => L.lists.dictation);
  assert((await below()).startsWith("Der Zaun") && !await hint(), "the text is the button for the list");
  await p.click("#list"); await p.waitForSelector(".text"); await p.click("#back"); await p.waitForSelector("#settings", {state: "hidden"});
  await p.evaluate(v => tell(v), {...base, state: "done", answer: ["Der Zaun ist neu und schon gestrichen."], changed: "change"}); await p.waitForSelector("#undo.on"); await fits("8changed"); assert(!await hint());
  await p.click("#undo"); assert((await calls()).includes('act {"what":"undo"}'));
  await p.evaluate(v => tell(v), {...base, state: "done", answer: [], changed: "delete"}); await fits("8deleted"); assert.equal(await below(), lists);
  await p.evaluate(v => tell(v), {...base, state: "done", answer: ["Text."], error: "unchanged"}); await fits("8unchanged"); assert(await hint()); assert(!await p.isVisible("#undo"));
  await p.evaluate(v => tell(v), {...base, state: "done", answer: ["Text."], error: "copied"}); await fits("8copied-only"); assert.equal(await below(), lists); assert(await hint());
  await p.evaluate(v => tell(v), {...base, state: "error", error: "unreachable"}); await fits("8error");
  await p.evaluate(v => tell(v), base);

  // Another computer is there: a second click on the switch chooses it, as on the box, and its name is on the big button
  const goes = to => p.evaluate(v => tell(v), {...base, to}), look = () => p.evaluate(() => look_for_others()), here = lang === "de" ? "Hier" : "Here";
  const offered = () => p.evaluate(() => [...document.querySelectorAll("#kinds button")].map(b => (b.ariaChecked === "true" ? "*" : "") + b.textContent));
  await calls(); await to(1); assert(await p.isHidden("#kinds") && !await p.locator("#modes svg").count(), "nobody else is there"); assert.deepEqual(await calls(), []);
  await p.evaluate(() => { computers = ["Büro", "Windows"]; }); await look(); await p.waitForSelector("#modes [aria-checked=true] svg");
  assert.equal(await name(), "", "here: nothing to say"); await fits("8goes-here");
  await to(1); await p.waitForSelector("#kinds.on"); assert.deepEqual(await offered(), ["*" + here, "Büro", "Windows"]); await fits("8goes-choose");
  await p.evaluate(v => tell(v), {...base, level: .3}); assert(await p.isVisible("#kinds"), "news of the engine do not close it");
  await p.keyboard.press("Escape"); await p.waitForSelector("#kinds:not(.on)", {state: "attached"}); assert.deepEqual(await calls(), []);
  for (const [from, i, chosen] of [["", 2, "Windows"], ["Windows", 1, "Büro"], ["Büro", 0, ""]]) {
    await goes(from); await to(1); await p.click(`#kinds button >> nth=${i}`);
    assert(await p.isHidden("#kinds")); assert.deepEqual(await calls(), [`dictate_to {"name":"${chosen}"}`], `after ${from}`);
  }
  await goes("Gone"); assert.equal(await name(), "Gone"); assert((await p.textContent("#list.news b")).includes("Gone") && !await hint(), "it is missing"); await fits("8goes-missing");
  await to(1); assert.equal((await offered()).length, 4); assert.match((await offered())[3], /^\*.*Gone/); await fits("8goes-missing-choose"); await p.keyboard.press("Escape");
  await p.evaluate(v => tell(v), {...base, to: "Gone", state: "done", answer: ["Text."]}); assert.equal(await below(), lists, "that it is missing matters more");
  await p.evaluate(() => { computers = null; }); await look(); await goes("Windows");
  assert(!await p.locator("#list.news").count(), "the server does not answer: nobody knows");
  await p.evaluate(() => { computers = ["Windows", ..."ABCDEFGH"].map(n => n.length > 1 ? n : `Computer-${n}-0123456789`); }); await look(); await to(1); await fits("8goes-many"); await p.keyboard.press("Escape");
  await goes("Computer-A-0123456789"); await fits("8goes-long");
  await p.evaluate(() => { computers = ["Windows"]; }); await look(); await goes("Windows"); assert.equal(await name(), "Windows"); await fits("8goes-windows");
  await p.evaluate(v => tell(v), {...base, to: "Windows", state: "done", answer: ["Text."]}); await fits("8goes-done");
  await p.evaluate(v => tell(v), {...base, to: "Windows", state: "done", answer: ["Text."], error: "absent", detail: "Windows"}); await fits("8goes-absent");
  assert((await hint()).includes("Windows") && !(await hint()).includes("%"));
  await goes("Windows"); await to(0); assert.equal(await name(), "", "only a dictation goes there"); await to(1); await calls();
  await goes("Windows"); await p.click("#list"); await p.waitForSelector(".text"); await calls();
  for (const [i, told, color] of [[1, "inserted", "good"], [3, "notInserted", "bad"]]) {
    await p.click(`.text:nth-child(${i}) button >> nth=1`); await p.waitForFunction(t => document.querySelector(`.text:nth-child(${t[0]}) .${t[2]}`)?.textContent === `${L[t[1]]}: Windows`, [i, told, color]);
  }
  assert.deepEqual(await calls(), ['insert_there {"id":"n","to":"Windows"}', 'insert_there {"id":"o","to":"Windows"}'], "one from before goes there, too");
  await fits("8goes-list"); await p.click("#back"); await p.waitForSelector("#settings", {state: "hidden"});
  await p.evaluate(() => { computers = []; }); await goes(""); await look(); await calls();

  await p.click("#list"); await p.waitForSelector(".text"); await fits("8list");
  await p.evaluate(v => tell(v), {...base, state: "writing"});
  await p.evaluate(() => { window.kept.dictations.unshift({id: "new", t: Date.now() / 1000, text: "Ganz neu."}); });
  await p.evaluate(v => tell(v), {...base, state: "done", answer: ["Ganz neu."]});
  await p.waitForFunction(() => document.querySelector(".said").textContent === "Ganz neu.");
  await calls(); await p.click(".text:nth-child(3) .said"); await p.waitForSelector(".text.more"); assert.deepEqual(await calls(), [], "to read it changes nothing");
  await p.click(".text.more button >> nth=0"); await p.waitForSelector(".text.more .good"); await fits("8copied");
  assert((await calls()).some(c => c.startsWith('copy {"text":"Der Zaun')));
  await p.click(".text.more button >> nth=1"); await p.waitForFunction(() => document.querySelector(".good").textContent === L.inserted);
  assert((await calls()).some(c => c.startsWith('insert {"text":"Der Zaun')));
  await p.click(".text:nth-child(4) button >> nth=1"); await p.waitForFunction(() => document.querySelector(".good").textContent === L.onlyCopied);
  await p.click(".text.more button >> nth=2"); assert(!(await calls()).some(c => c.startsWith("forget")), "not by a slip"); await fits("8sure");
  await p.click(".sure"); await p.waitForFunction(() => document.querySelectorAll(".text").length === 3);
  await p.evaluate(() => { window.kept = null; return read_texts(); }); await p.waitForFunction(() => !document.querySelector(".text")); await fits("8old");
  await p.evaluate(v => tell(v), base); await calls();
  await p.click("#back"); await p.waitForSelector("#settings", {state: "hidden"}); assert.deepEqual(await calls(), [], "still dictation");
  await p.evaluate(() => heard_hidden()); await p.waitForSelector(".frame.ask");
  assert((await calls()).includes('dictates {"on":false}'), "its list is out of sight");

  // The kids mode: whoever speaks, until it is something else again
  await to(0); await p.waitForSelector("#kinds.on"); await fits("9kinds"); await p.keyboard.press("Escape"); await p.waitForSelector("#kinds:not(.on)", {state: "attached"});
  await to(0); await p.mouse.click(240, 300); assert.deepEqual(await calls(), [], "closing it is no question"); assert(await p.isHidden("#kinds"));
  await to(0); await p.click("#kinds .kids"); await p.waitForSelector(".frame.kids"); assert.equal((await p.textContent("#modes [aria-checked=true]")).trim(), await p.evaluate(() => L.modes.kids)); await fits("9kids"); assert.deepEqual(await calls(), ['kids {"on":true}', 'act {"what":"home"}']);
  await p.click("#list"); await p.waitForSelector(".item"); assert.match(await p.textContent(".item"), /Himmel/); await row(0); await p.waitForSelector(".turn"); await calls();
  await p.click(".on-with"); await p.waitForSelector("#settings", {state: "hidden"});
  assert.deepEqual(await calls(), ['go_on {"id":"k","kids":true}', 'act {"what":"down"}', 'act {"what":"up"}']);
  await p.evaluate(v => tell(v), {...base, state: "error", error: "kids"}); await fits("9nokids");
  await to(0); await p.click("#kinds .ask"); await p.evaluate(v => tell(v), base); assert((await calls()).includes('kids {"on":false}'));

  // Older conversations: read one, go on with it
  await p.click("#list"); await p.waitForSelector(".item"); await fits("9list"); await row(1); await p.waitForSelector(".turn"); await fits("9one"); await calls();
  // Its answers can be heard again, as far as they are still there, and then one is back at the same place
  assert.equal(await p.locator(".turn button").count(), 1); await p.evaluate(() => { $("page").scrollTop = 0; }); await fits("9again"); await p.evaluate(() => { $("page").scrollTop = 40; document.querySelector(".turn button").click(); }); await p.waitForSelector("#settings", {state: "hidden"}); assert.deepEqual(await calls(), ['read_again {"job":"j1"}']);
  await p.evaluate(v => tell(v), {...base, state: "speaking", question: q, answer: [a]}); await p.evaluate(v => tell(v), {...base, state: "done", question: q, answer: [a]});
  await p.click("#leave"); await p.waitForSelector(".turn"); assert.deepEqual(await calls(), ['act {"what":"home"}']); assert.equal(await p.evaluate(() => $("page").scrollTop), 40);
  await p.evaluate(v => tell(v), base); await p.click(".turn button"); await p.evaluate(v => tell(v), {...base, state: "listening"}); await p.evaluate(v => tell(v), {...base, state: "done", question: "Neu?", answer: [a]});
  await p.click("#leave"); assert(await p.isHidden("#settings"), "asked something else since"); await p.evaluate(v => tell(v), base);
  await p.click("#list"); await p.waitForSelector(".item"); await row(1); await p.waitForSelector(".turn"); await calls();
  await p.click(".on-with"); await p.waitForSelector("#settings", {state: "hidden"});
  assert.deepEqual(await calls(), ['go_on {"id":"b","kids":false}', 'act {"what":"down"}', 'act {"what":"up"}']);
  await p.evaluate(() => { window.talks_there = false; }); await p.click("#list"); await p.waitForFunction(t => document.querySelector("#page").textContent.includes(t), await p.evaluate(() => L.oldServer)); await fits("9old");
  await p.click("#back"); await calls();
  // Two fingers to the side
  await p.mouse.move(240, 240); await p.mouse.wheel(60, 0); await p.waitForSelector(".frame.dictation"); await p.waitForTimeout(650); await p.mouse.wheel(-60, 0); await p.waitForSelector(".frame.ask");

  // By voice
  for (const [what, there, name] of [["open.dictations", ".text, #texts", "dictation"], ["open.meetings", ".item", "meeting"], ["open.settings", ".tiles", "meeting"], ["meeting.start", ".frame.meeting", "meeting"]]) {
    await p.evaluate(w => voice(w), what); await p.waitForSelector(there); assert.equal(await p.evaluate(() => mode), name);
  }
  await calls(); await p.evaluate(() => voice("open.home")); await p.waitForSelector(".frame.ask");
  await p.evaluate(() => voice("server.2")); await p.waitForTimeout(100);
  assert((await calls()).some(c => c.startsWith('called {"names":["')));

  // Windows leaves a window where it is that refuses the keys, so every click asks for it
  assert.equal(await p.evaluate(() => { calls.length = 0; $("open").dispatchEvent(new PointerEvent("pointerdown", {bubbles: true, button: 0})); return calls.filter(([n]) => n === "to_the_front").length; }), 1);

  // How to use it stands nowhere, and the buttons have the room
  for (const i of [0, 1, 2]) { await to(i); await p.waitForSelector(".frame.calm"); assert.equal(await hint(), ""); }
  await to(0); await calls();
  // The apps: behind the tile of the server the choice, one click changes over, the arrow leads back
  await p.click("#apps"); await p.waitForSelector(".tile"); await fits("1apps"); assert.equal(await p.locator(".tile").count(), 1);
  await tile(0); await p.waitForSelector(".bad"); await p.click("#back"); await heading("Apps"); await tile(0); await p.waitForSelector(".bad"); await fits("1servers");
  await row(1); await p.waitForSelector("#settings", {state: "hidden"});
  assert((await calls()).includes('use_server {"at":1}'));
  await p.click("#apps"); assert.equal(await p.getAttribute(".tile use", "href"), "#i-work"); await p.click("#back");

  await p.click("#open"); await p.waitForFunction(() => !document.querySelector("#page").textContent.includes("…")); await fits("1home");
  await tile(0); await row(2); await fits("2new");
  await p.waitForFunction(() => calls.some(([n, x]) => n === "typing" && x.on) || (document.querySelector("input").focus(), false));
  // Somebody goes on in another program, as Windows tells it: the keyboard stays there until the next click
  const typed = async () => { await p.waitForTimeout(120); return (await calls()).filter(c => c.startsWith("typing")); };
  await typed();
  await p.evaluate(() => { document.activeElement.dispatchEvent(new FocusEvent("focusout", {bubbles: true})); dispatchEvent(new FocusEvent("blur")); });
  assert.deepEqual(await typed(), []); await p.click("input >> nth=0"); assert.deepEqual(await typed(), ['typing {"on":true}']);
  await p.evaluate(() => document.activeElement.blur()); assert.deepEqual(await typed(), ['typing {"on":false}']);
  await p.fill("input >> nth=0", "wrong"); await p.click(".do.main"); await p.waitForSelector(".note.bad"); await fits("2wrong");
  await p.fill("input >> nth=0", "http://new#t"); await p.fill("input >> nth=1", "Garten"); await p.click(".places button >> nth=2"); await p.click(".do.main");
  await p.waitForSelector(".item >> nth=3"); await fits("2added");
  assert((await calls()).includes('set_server {"at":null,"name":"Garten","place":"cloud","text":"http://new#t"}'));
  await p.click(".pen >> nth=2"); await fits("3edit");
  await p.click(".do >> nth=0"); await fits("3remove"); await p.click(".do.main"); await p.waitForFunction(() => document.querySelectorAll(".item").length === 3);
  assert((await calls()).includes('remove_server {"at":2}'));
  await p.click("#back");

  await tile(1); await fits("4mic"); await row(2);
  assert((await calls()).includes('choose {"devices":{"microphone":"b","speaker":null}}'));
  await p.click("#back"); await tile(2); await p.click(".switch"); await p.waitForSelector("[aria-checked=true] .switch"); assert((await calls()).includes('chime {"on":true}')); await fits("4speaker"); await p.click("#back");

  await tile(3); await fits("5keys"); await row(2); await p.waitForSelector('[aria-checked=false]');
  assert((await calls()).includes('correct {"on":false}'));
  await row(3); await p.waitForSelector('.item:nth-of-type(4)[aria-checked=true]'); await fits("5from_box");
  assert((await calls()).includes('from_box {"on":true}'));
  await p.fill("#page input", "Büro 2"); await p.keyboard.press("Enter"); await p.waitForFunction(() => document.querySelector("#page input").value === "Büro2"); await fits("5name");
  assert((await calls()).includes('call_it {"name":"Büro 2"}'));
  await row(0); await fits("5talk"); await p.click("#back"); await row(1); await fits("5dictate");
  for (const [keys, sent] of [["Control+Shift+KeyX", true], ["KeyJ", false], ["Control+Shift+KeyJ", true]]) {
    if (!await p.isVisible(".wait")) await p.click(".do");
    await p.keyboard.press(keys);
    if (sent) await p.waitForSelector(".big:not(.wait)");
    if (keys.endsWith("X")) await fits("5taken");
  }
  assert.equal(await p.textContent(".big"), "⌃ ⇧ J");
  assert((await calls()).includes('shortcut {"which":"dictate","keys":"Control+Shift+KeyJ"}'));
  await p.keyboard.press("Escape"); assert((await p.textContent("#page")).includes("⌃ ⌥ K")); await p.keyboard.press("Escape");

  await tile(4); await row(0); await p.waitForSelector('[aria-checked=true]'); await fits("6window");
  assert((await calls()).includes('on_top {"on":true}'));
  await p.click(".item:nth-of-type(2)"); assert((await calls()).includes('to_tray {"on":true}'));
  // The designs of the box: every one is readable everywhere, and the choice stays
  const names = await p.evaluate(() => DESIGNS.map(d => d.id)); assert(names.length >= 5);
  for (const [i, name] of [...names.entries()].reverse()) {
    await row(3 + i); assert.equal(await p.evaluate(() => localStorage.design), name); await fits("8" + name + "-choice");
    assert.equal(await p.evaluate(() => getComputedStyle(document.body).color), await p.evaluate(() => { const e = document.createElement("i"); e.style.color = design.colors.fg; document.body.append(e); const c = getComputedStyle(e).color; e.remove(); return c; }));
    await p.click("#back"); await fits("8" + name + "-tiles"); await p.click("#back");
    for (const mode of ["ask", "kids", "dictation", "meeting"]) { await p.evaluate(m => set_mode(m), mode); await fits("8" + name + "-" + mode); }
    await p.evaluate(() => set_mode("ask"));
    for (const [look, v] of [["listen", LOOKS.listen], ["think", LOOKS.think], ["speak", LOOKS.speak]]) { await p.evaluate(v => tell(v), {...base, ...v}); await p.waitForTimeout(200); await fits("8" + name + "-" + look); }
    await p.evaluate(v => tell(v), base); await p.click("#open"); await tile(4);
  }
  await calls();
  await p.click("#back"); await tile(5); await p.waitForFunction(() => document.querySelector("#page").textContent.includes("1a2b")); await fits("7about");
  for (let i = 0; i < 2; i++) await p.keyboard.press("Escape");
  assert(await p.isHidden("#settings"));
  await p.close();

  // The first start: nothing is connected, so it offers to set up a server, in a terminal. And the frame that Windows leaves to us
  const f = await b.newPage({viewport: {width: 480, height: 480}, locale, userAgent: "Windows"}), de = lang === "de";
  f.setDefaultTimeout(3000);
  f.on("pageerror", e => { throw e; });
  await f.addInitScript(pretend, {...base, state: "error", error: "setup"});
  await f.addInitScript(() => {
    const {core, event} = window.__TAURI__, invoke = core.invoke;
    core.invoke = async (n, x) => n === "servers" ? [window.there || [], 0] : n === "install" || n === "frame" ? (calls.push([n, x?.what]), null) : invoke(n, x);
    const listen = event.listen;
    event.listen = async (n, f) => { if (n === "connected") window.connected = () => f({}); return listen(n, f); };
  });
  await f.goto("file:///ui/index.html");
  await f.waitForSelector("#page .do.main");
  const seen = async (name, text) => {
    assert((await f.textContent("#page")).includes(text), `${name}: ${await f.textContent("#page")}`);
    assert(await f.evaluate(() => $("page").scrollWidth <= $("page").clientWidth && $("page").scrollHeight <= $("page").clientHeight), `${name}: too big`);
    if (SHOT) await f.screenshot({path: `${SHOT}/${lang}-9install-${name}.png`});
  };
  await seen("start", "4 GB");
  await f.click(".do.main");
  await f.waitForFunction(() => !document.querySelector("#page .do.main"));
  await seen("terminal", de ? "Beantworte dort die Fragen" : "answer the questions there");
  assert.equal(await f.evaluate(() => calls.filter(c => c[0] === "install").length), 1);
  await f.evaluate(() => { window.there = [{name: "", place: "home", url: "http://127.0.0.1:10041"}]; return connected(); });
  await f.waitForSelector("#settings", {state: "hidden"});
  // Nothing at the top may lie over something else, and both buttons are there on every screen
  const boxes = await f.evaluate(() => ["#minimise", "#shut", "#mute", "#rec"].map(q => { const r = document.querySelector(q).getBoundingClientRect(); return [r.left, r.right]; }));
  assert(boxes[3][1] <= boxes[2][0] && boxes[2][1] <= boxes[0][0] && boxes[0][1] <= boxes[1][0] && boxes[1][1] === 480, JSON.stringify(boxes));
  await f.click("#minimise"); await f.click("#open");
  if (SHOT) await f.screenshot({path: `${SHOT}/${lang}-9windows-settings.png`});
  assert(await f.evaluate(() => $("title").getBoundingClientRect().right <= $("frame").getBoundingClientRect().left && $("title").scrollWidth <= $("title").clientWidth), "the title has room");
  const dragged = () => f.evaluate(() => calls.filter(c => c[0] === "drag").length);
  await f.mouse.move(200, 25); await f.mouse.down(); await f.mouse.move(260, 60, {steps: 5}); await f.mouse.up();
  assert.equal(await dragged(), 6, "also in the settings");
  await f.click("#shut");
  assert.deepEqual(await f.evaluate(() => calls.filter(c => c[0] === "frame").map(c => c[1])), ["minimise", "close"]);
  await f.click("#back");
  if (SHOT) await f.screenshot({path: `${SHOT}/${lang}-9windows-start.png`});
  await f.close();

  // An iPhone: the same screen, higher, and nothing on it that only a computer has
  const i = await b.newPage({viewport: {width: 480, height: 1038}, locale, hasTouch: true, userAgent: "Mozilla/5.0 (iPhone; CPU iPhone OS 27_3 like Mac OS X)"});
  i.setDefaultTimeout(3000);
  i.on("pageerror", e => { throw e; });
  await i.addInitScript(pretend, base);
  await i.goto("file:///ui/index.html");
  await i.waitForFunction(() => document.getElementById("apps").classList.contains("on"));
  await i.evaluate(() => document.fonts.ready);
  const pic = async name => { if (SHOT) { await i.waitForTimeout(200); await i.screenshot({path: `${SHOT}/${lang}-phone-${name}.png`}); } };
  await pic("start");
  const called = n => i.evaluate(n => calls.splice(0).filter(c => n.includes(c[0])).map(c => c[1]?.what || c[0]), n);
  assert.deepEqual(await called(["menu", "typing", "frame", "drag", "to_the_front"]), [], "a phone has no window");
  await i.touchscreen.tap(240, 480);
  assert.deepEqual(await called(["act"]), ["down", "up"], "the big button is in the middle");
  await i.evaluate(v => tell(v), {...base, state: "done", question: q, answer: [a, a, a]});
  await pic("done");
  await i.evaluate(v => tell(v), base);
  await i.click("#open");
  await i.waitForFunction(() => document.querySelector(".tile .detail").textContent !== "…");
  await pic("settings");
  assert.equal(await i.locator(".tile").count(), 5);
  await i.click(".tile >> nth=3");
  assert.equal(await i.locator("#page .note").count(), 4, "how to add the widget");
  await pic("widget");
  await i.click("#back");
  await i.click(".tile >> nth=2");
  assert.equal(await i.locator(".switch").count(), 0, "only the designs");
  await i.evaluate(() => { calls.length = 0; });
  await i.click("#page .spot >> nth=2");
  assert.deepEqual(await i.evaluate(() => calls.filter(c => c[0] === "looks").map(c => c[1].design)), ["paper"], "the widget gets the design");
  await pic("designs");
  // The page of `kiste phone` hands over a connection: it is shown, and nothing happens before somebody agrees
  await i.evaluate(() => { calls.length = 0; offer(["http://10.0.0.9:10041", "http://10.0.0.9:10041#tok"]); });
  await i.waitForFunction(() => document.querySelector("#page .note")?.textContent === "http://10.0.0.9:10041");
  await pic("offered");
  assert(!(await i.evaluate(() => calls.map(c => c[0]))).includes("set_server"));
  await i.click(".pair button >> nth=-1");
  await i.waitForFunction(() => calls.some(c => c[0] === "set_server"));
  assert.deepEqual(await i.evaluate(() => { const c = calls.find(c => c[0] === "set_server")[1]; return [c.at, c.text]; }), [null, "http://10.0.0.9:10041#tok"]);
  // Nobody has opened the settings before: the way back leads to them all the same
  await i.reload();
  await i.evaluate(() => offer(["http://10.0.0.9:10041", "http://10.0.0.9:10041#tok"]));
  await i.waitForFunction(() => document.querySelector("#page .note")?.textContent === "http://10.0.0.9:10041");
  await i.click("#back");
  await i.click("#back");
  await i.waitForFunction(() => document.querySelectorAll(".tile .detail").length && ![...document.querySelectorAll(".tile .detail")].some(d => d.textContent === "…"));
  await i.close();

  // Android: the widget gets the design as well, and one button adds it
  const d = await b.newPage({viewport: {width: 480, height: 1038}, locale, hasTouch: true, userAgent: "Mozilla/5.0 (Linux; Android 16; Pixel 10)"});
  d.setDefaultTimeout(3000);
  d.on("pageerror", e => { throw e; });
  await d.addInitScript(pretend, base);
  await d.goto("file:///ui/index.html");
  await d.waitForFunction(() => document.getElementById("apps").classList.contains("on"));
  await d.click("#open");
  await d.waitForFunction(() => document.querySelector(".tile .detail").textContent !== "…");
  await d.click(".tile >> nth=3");
  await d.click(".pair button");
  await d.click("#back");
  await d.click(".tile >> nth=2");
  await d.click("#page .spot >> nth=2");
  assert.deepEqual(await d.evaluate(() => calls.filter(c => ["widget", "looks"].includes(c[0])).map(c => c[1]?.design || c[0]).slice(-2)), ["widget", "paper"]);
  await d.close();

  // What rarely happens: a quota that is used up, a server without this or that, keys at the wrong moment
  const c = await b.newPage({viewport: {width: 480, height: 480}, locale, userAgent: "Mac"});
  c.setDefaultTimeout(3000);
  c.on("pageerror", e => { throw e; });
  await c.addInitScript(pretend, base);
  await c.addInitScript(() => {
    const {core} = window.__TAURI__, invoke = core.invoke;
    window.answers = {};   // of the program, instead of the usual ones
    core.invoke = async (n, x) => { if (!(n in answers)) return invoke(n, x); calls.push([n, x]); if (answers[n] instanceof Error) throw answers[n].message; return answers[n]; };
  });
  await c.goto("file:///ui/index.html");
  await c.waitForFunction(() => document.getElementById("apps").classList.contains("on"));
  const says = (sel, text) => c.waitForFunction(([s, t]) => document.querySelector(s)?.textContent.includes(t), [sel, text]);
  const did = () => c.evaluate(() => calls.splice(0).filter(([n]) => n === "act").map(([, x]) => x.what));
  const T = await c.evaluate(() => structuredClone({...L, errors: L.errors})), limit = more => ({label: "Week", used: .5, resets_at: null, window_s: null, status: "allowed", ...more});
  const seconds = n => Math.floor(Date.now() / 1000) + n;
  await c.click("#quota");
  for (const [l, text] of [[limit({status: "rejected"}), T.usedUp], [limit({resets_at: seconds(-5), window_s: 60}), T.resetsNow], [limit({resets_at: seconds(600), window_s: 3600}), "10 min"],
    [limit({resets_at: seconds(20 * 86400), window_s: 30 * 86400}), T.resets]]) {
    await c.evaluate(l => { window.limits = [l]; }, l); await c.click("#rings"); await says("#rings footer", text);
  }
  await c.evaluate(() => { answers.usage = {updated: null, limits: null}; }); await c.click("#rings"); await says("#of", T.noQuota);
  await c.evaluate(() => { answers.usage = null; }); await c.click("#rings"); await says("#side", T.failed);
  await c.evaluate(() => { usage = null; rings(); servers = []; rings(); }); await says("#of", T.none);
  await c.click("#back"); await c.evaluate(() => { answers = {}; return load(); });

  // Errors that say more, a break, the right button of the mouse
  await c.evaluate(v => tell(v), {...base, state: "error", error: "refused", detail: "No room left"}); assert((await c.textContent("#hint")).includes("No room left"));
  await c.evaluate(v => tell(v), {...base, state: "error", error: "something new"}); assert.equal((await c.textContent("#state")).split("\n")[0], T.error.split("\n")[0]);
  await c.evaluate(v => tell(v), {...base, state: "speaking", paused: true, answer: [a], level: .5}); await c.waitForTimeout(150);
  assert.equal(await c.evaluate(() => $("pause").ariaLabel), T.resume);
  await c.click("#text", {button: "right"}); await did();
  await c.click("#mute2"); assert.deepEqual(await did(), ["mute"]);
  await c.evaluate(v => tell(v), {...base, state: "error", error: "unreachable", unsent: true}); await c.click("#again"); assert.deepEqual(await did(), ["again"]);
  await c.evaluate(v => tell(v), {...base, state: "thinking", question: q}); await c.mouse.click(240, 420); assert.deepEqual(await did(), ["down", "up"], "below the question it can be stopped");
  await c.evaluate(v => tell(v), base);
  await c.keyboard.down("Space"); await c.evaluate(() => press()); await c.evaluate(() => dispatchEvent(new Event("blur"))); await c.keyboard.up("Space");
  assert.deepEqual(await did(), ["down", "up"], "once, however often it is let go");
  for (const wave of ["lines", "blocks"]) {
    await c.evaluate(w => { design = {...design, wave: w}; }, wave);
    for (const more of [{state: "listening", dictation: true}, {state: "listening", about: "meetings:x"}, {state: "speaking", answer: [a]}]) { await c.evaluate(v => tell(v), {...base, level: .7, ...more}); await c.waitForTimeout(80); }
  }
  await c.evaluate(v => { tell(v); set_mode("ask"); }, base);

  // Older servers and none at all
  await c.click("#open"); await c.waitForSelector(".tile");
  await c.evaluate(() => { answers.server_version = null; }); await c.click(".tile >> nth=5"); await says("#page", T.unknown); await c.click("#back");
  await c.click(".tile >> nth=0"); await c.click(".pen >> nth=0");
  await c.evaluate(() => { answers.set_server = Error("what is this"); }); await c.focus("input >> nth=1"); await c.keyboard.press("Enter"); await says(".note.bad", T.error.split("\n")[0]);
  await c.click(".do >> nth=0"); await c.click(".do >> nth=0"); assert.equal(await c.locator("input").count(), 2, "not removed after all");
  await c.evaluate(() => { servers = [{name: "Far", place: "cloud", url: "http://10.0.0.5:1"}]; go(choose); }); await c.click(".item >> nth=-1"); await says("#page", T.installHave);
  await c.evaluate(() => { answers.install = Error("no terminal"); }); await c.click(".do.main"); await says(".note.bad", "no terminal"); await c.click("#back"); assert.equal(await c.locator(".item").count(), 3);
  await c.evaluate(() => { answers = {}; servers = []; go(home); }); await says(".tile .detail", T.none); await c.click(".tile >> nth=5"); await says("#page", T.none);
  await c.evaluate(() => load()); await c.click("#back");

  // Keys: Escape gives up, a modifier alone is none yet
  await c.click(".tile >> nth=3"); await c.click(".item >> nth=0"); await c.click(".do"); await c.waitForSelector(".wait");
  await c.keyboard.press("Shift"); await c.keyboard.press("Meta+Alt+KeyJ"); await c.waitForSelector(".big:not(.wait)"); assert.equal(await c.textContent(".big"), "⌥ ⌘ J");
  await c.click(".do"); await c.keyboard.press("Escape"); await c.waitForSelector(".big:not(.wait)"); await c.click(".do"); await c.click(".do"); assert.equal(await c.locator(".wait").count(), 0);
  await c.click("#back"); await c.click("#back"); await c.click(".tile >> nth=2"); await c.click(".item >> nth=0"); await c.click("#back"); await c.click("#back");

  // Lists of a server that is older, gone, or empty
  for (const [mode, command, empty, sel] of [["ask", "conversations", {conversations: []}, T.noTalks], ["dictation", "dictations", {days: 7, dictations: []}, T.noDictations], ["meeting", "meetings", {online: true, meetings: []}, T.noRecordings]]) {
    await c.evaluate(([m, n]) => { set_mode(m); answers[n] = null; open_page(MODES[m].list); }, [mode, command]); await says("#page", mode === "meeting" ? T.oldList : T.oldServer);
    await c.click("#back"); await c.evaluate(([m, n, e]) => { answers[n] = e; open_page(MODES[m].list); }, [mode, command, empty]); await says("#page", sel); await c.click("#back");
  }
  await c.evaluate(() => { answers = {conversation: null, go_on: false}; set_mode("ask"); open_page(talks); }); await c.click(".item"); await says("#page", T.oldServer);
  await c.evaluate(() => { answers = {go_on: false}; go(talks); }); await c.click(".item"); await c.click(".on-with"); await c.waitForSelector(".item");
  await c.evaluate(() => { answers = {}; }); await c.click(".item"); await c.evaluate(v => tell(v), {...base, new: true}); await did(); await c.click(".on-with"); await c.waitForSelector("#settings", {state: "hidden"});
  assert.deepEqual(await did(), ["new", "down", "up"], "it was to be a new one, but now it goes on");
  await c.evaluate(v => tell(v), base);

  // What becomes of a meeting, in words
  const about = m => c.evaluate(m => condition(m), {state: "ready", days: 7, ...m});
  assert.equal(await about({state: "?"}), T.meetingStates.ready); assert((await about({state: "names", days: 1})).includes(T.soundToday)); assert((await about({state: "names", days: 3})).includes("3"));
  await c.evaluate(() => set_mode("meeting"));
  for (const [m, text] of [[{phase: "saving"}, T.saving], [{seconds: 9, sending: true}, T.onItsWay], [{seconds: 9, waiting: 1}, T.staysHere], [{seconds: 9}, T.isThere]]) { await c.evaluate(m => window.meet(m), m); await says("#hint", text); }
  assert.equal(await c.evaluate(() => when({t: 0})), T.noDate);
  await c.close();
}));
await b.close();
console.log("Window of the app: ok");
