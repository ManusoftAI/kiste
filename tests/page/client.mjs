// The window of the app (client/desktop/ui) in a real browser; the engine behind it only pretends. SHOT=<folder> keeps pictures.
import {chromium} from "playwright";
import {strict as assert} from "node:assert";
const SHOT = process.env.SHOT, b = await chromium.launch();
const base = {state: "ready", dictation: false, latched: false, paused: false, muted: false, new: false, seconds: 0, level: 0, question: "", answer: [], error: "", detail: "", unsent: false};
const q = "Habe ich das Gartenhaus je fertig gebaut?", a = "In deiner Notiz vom März steht: dieses Wochenende, ganz sicher.";
const LOOKS = {
  ready: {}, listen: {state: "listening", latched: true, seconds: 3, level: .6}, think: {state: "thinking", question: q},
  speak: {state: "speaking", question: q, answer: [a, "In denen vom April, Mai und Juni auch."], level: .5},
  done: {state: "done", question: q, answer: [a, a, a, a, a]}, silent: {state: "error", error: "silent"}, unsent: {state: "error", error: "unreachable", unsent: true},
  setup: {state: "error", error: "setup"}, muted: {muted: true, new: true}, sending: {state: "sending"},
  dictate: {state: "listening", dictation: true, latched: true, seconds: 3, level: .6}, writing: {state: "writing"}, copied: {state: "done", answer: [a], error: "copied"},
  access: {state: "error", error: "access"}, system: {state: "error", error: "system"}, old: {state: "error", error: "old", unsent: true},
};

function pretend(base) {   // runs in the page: what main.rs does
  window.calls = [];
  const servers = [{name: "", place: "home", url: "http://10.0.0.5:10041"}, {name: "", place: "work", url: "http://127.0.0.1:10041"}];
  let active = 0;
  const p = {shortcut: "Control+Alt+KeyK", dictate: "Control+Alt+KeyD", correct: true, autostart: false, on_top: false, version: "0.3.0", devices: {microphone: "a", speaker: null},
    microphones: [["a", "MacBook Pro-Mikrofon"], ["b", "AirPods Pro"]], speakers: [["c", "AirPods Pro"]]};
  const does = {
    view: () => base, page: () => structuredClone(p), servers: () => [structuredClone(servers), active], reachable: ({at}) => at !== 1, server_version: () => "0.3.0 (1a2b3c4, 2026-12-28)",
    usage: () => { const t = Math.floor(Date.now() / 1000); return {name: "Claude", updated: t - 130, age_s: 130, error: null, limits: structuredClone(window.limits || [
      {label: "5 Stunden", used: .27, resets_at: t + 8000, window_s: 18000, status: "allowed"}, {label: "Woche", used: .34, resets_at: t + 290000, window_s: 604800, status: "allowed"}])}; },
    use_server: ({at}) => { active = at; }, on_top: ({on}) => { p.on_top = on; }, autostart: ({on}) => on, shortcut: ({keys}) => !keys.includes("KeyX"),
    remove_server: ({at}) => { servers.splice(at, 1); active = 0; },
    set_server: ({at, name, place, text}) => {
      if (text === "wrong") throw "token";
      if (at === null) active = servers.push({name, place, url: "http://new"}) - 1;
      else Object.assign(servers[at], {name, place});
    },
  };
  window.__TAURI__ = {core: {invoke: async (n, x) => { calls.push([n, x]); return does[n]?.(x); }}, event: {listen: async (n, f) => { window.tell = v => f({payload: v}); }}};
}

for (const locale of ["de-DE", "en-US"]) {
  const p = await b.newPage({viewport: {width: 480, height: 480}, locale, userAgent: "Mac"}), lang = locale.slice(0, 2);
  p.setDefaultTimeout(3000);
  p.on("pageerror", e => { throw e; });
  p.on("console", m => { if (m.type() === "error") throw Error(m.text()); });
  await p.addInitScript(pretend, base);
  await p.goto("file:///ui/index.html");
  await p.waitForFunction(() => window.tell && document.getElementById("where").classList.contains("on"));
  await p.evaluate(() => document.fonts.ready);
  const shot = async name => { if (SHOT) { await p.waitForTimeout(200); await p.screenshot({path: `${SHOT}/${lang}-${name}.png`}); } };
  // Nothing may be cut off at the side, whatever the language. Only the names of devices are, on the tiles
  const fits = async name => {
    assert.deepEqual(await p.evaluate(() => [...document.querySelectorAll("#page *, #title, #hint, #state")].filter(e => e.offsetWidth && e.scrollWidth > e.clientWidth + 1 && !e.matches(".tile .detail, .tile, .tile > div"))
      .map(e => e.textContent)), [], `${lang} ${name}: too long`);
    await shot(name);
  };
  const calls = async () => (await p.evaluate(() => calls.splice(0))).map(([n, x]) => n + (x ? " " + JSON.stringify(x) : ""));
  const title = () => p.textContent("#title"), tile = i => p.click(`.tile >> nth=${i}`), row = i => p.click(`.item >> nth=${i}`);

  assert.deepEqual(await p.evaluate(() => { const keys = o => Object.entries(o).flatMap(([k, v]) => typeof v === "object" ? keys(v).map(x => k + "." + x) : k).sort(); return keys(TEXTS.de).filter(k => !keys(TEXTS.en).includes(k)).concat(keys(TEXTS.en).filter(k => !keys(TEXTS.de).includes(k))); }), []);
  for (const [name, v] of Object.entries(LOOKS)) {
    await p.evaluate(v => tell(v), {...base, ...v});
    await fits("0" + name);
  }
  await p.evaluate(v => tell(v), base);

  // The key: ball, wave, space bar
  await calls();
  await p.mouse.move(240, 190); await p.mouse.down(); await p.evaluate(v => tell(v), {...base, state: "listening"}); await p.mouse.up();
  await p.mouse.click(240, 300);
  await p.keyboard.down("Space"); await p.keyboard.up("Space"); await p.keyboard.press("Escape");
  assert.deepEqual(await calls(), ["down", "up", "down", "up", "down", "up", "stop"].map(what => `act {"what":"${what}"}`));
  // Back from an answer, by the arrow or Escape. While it is read out the same place pauses it
  for (const [state, what] of [["speaking", "pause"], ["done", "home"]]) {
    await p.evaluate(v => tell(v), {...base, state, answer: ["Yes."]});
    await p.click("#pause"); await p.keyboard.press("Escape");
    assert.deepEqual(await calls(), [what, state === "done" ? "home" : "stop"].map(what => `act {"what":"${what}"}`));
  }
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

  // The symbol of the server in use leads to the choice, one click changes over
  await p.click("#where"); await p.waitForSelector(".bad"); await fits("1servers");
  await row(1); await p.waitForSelector("#settings", {state: "hidden"});
  assert((await calls()).includes('use_server {"at":1}'));
  assert.equal(await p.getAttribute("#where use", "href"), "#i-work");

  await p.click("#open"); await p.waitForFunction(() => !document.querySelector("#page").textContent.includes("…")); await fits("1home");
  await tile(0); await row(2); await fits("2new");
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
  await p.click("#back"); await tile(2); await fits("4speaker"); await p.click("#back");

  await tile(3); await fits("5keys"); await row(2); await p.waitForSelector('[aria-checked=false]');
  assert((await calls()).includes('correct {"on":false}'));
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
  await p.click("#back"); await tile(5); await p.waitForFunction(() => document.querySelector("#page").textContent.includes("1a2b")); await fits("7about");
  for (let i = 0; i < 2; i++) await p.keyboard.press("Escape");
  assert(await p.isHidden("#settings"));
  await p.close();
}
await b.close();
console.log("Window of the app: ok");
