// The website as site/build.py makes it: the box that can be tried out, the designs, and the line to copy.
import assert from "node:assert";
import { existsSync, readFileSync } from "node:fs";
import { chromium } from "./counted.mjs";

const HOME = "http://kiste.test/site/", browser = await chromium.launch();
async function open(path, userAgent, permissions = []) {
  const context = await browser.newContext({ userAgent, permissions, viewport: { width: 1200, height: 900 } }), page = await context.newPage(), missing = [];
  await page.route("**/*", r => {
    const file = new URL(r.request().url()).pathname.replace(/\/$/, "/index.html");
    if (existsSync(file)) return r.fulfill({ body: readFileSync(file), contentType: file.endsWith(".html") ? "text/html" : file.endsWith(".js") ? "text/javascript" : file.endsWith(".css") ? "text/css" : undefined });
    missing.push(file);
    return r.abort();
  });
  page.on("pageerror", e => { throw e; });
  await page.addInitScript(() => {   // the answer of the box takes seconds: here they are short
    const real = window.setTimeout;
    window.setTimeout = (f, ms, ...more) => real(f, ms / 40, ...more);
  });
  await page.goto(HOME + path);
  return { page, missing };
}
const screen = page => page.locator("#screen").getAttribute("src");

for (const [path, code] of [["", "en"], ["de/", "de"]]) {
  const { page, missing } = await open(path);
  assert.match(await screen(page), new RegExp(`screens/${code}-sunset-home.webp$`));
  // Pressed it listens, once more it thinks, speaks and goes back by itself
  await page.locator("#box").hover();
  await page.evaluate(() => {
    window.shown = [];
    new MutationObserver(() => window.shown.push([document.getElementById("screen").getAttribute("src").match(/-(\w+)\.webp/)[1], document.getElementById("hint").style.visibility])).observe(document.getElementById("screen"), { attributes: true });
  });
  await page.locator("#box").click();
  await page.waitForFunction(() => window.shown.length === 5, null, { timeout: 5000 });
  assert.deepEqual(await page.evaluate(() => window.shown), [["listen", "hidden"], ["think", "hidden"], ["speak", "hidden"], ["done", "hidden"], ["home", ""]]);
  // Every design changes the whole page
  const seen = new Set();
  for (const button of await page.locator("[data-design]").all()) {
    await button.click();
    assert.equal(await button.getAttribute("aria-pressed"), "true");
    assert.equal(await page.locator("[data-design][aria-pressed=true]").count(), 1);
    assert.match(await screen(page), new RegExp(`-${await button.getAttribute("data-design")}-`));
    seen.add(await page.evaluate(() => document.documentElement.style.cssText));
  }
  assert.equal(seen.size, await page.locator("[data-design]").count());
  assert.deepEqual(missing, []);
}

// The line for the own system stands there, the other one is a tap away
for (const [agent, mine, other] of [["Mozilla/5.0 (Windows NT 10.0; Win64; x64)", "windows", "unix"], ["Mozilla/5.0 (Macintosh)", "unix", "windows"]]) {
  const { page } = await open("", agent, ["clipboard-read", "clipboard-write"]);
  assert.ok(await page.locator(`.cmd[data-is=${mine}]`).isVisible() && !await page.locator(`.cmd[data-is=${other}]`).isVisible());
  await page.locator(`[data-for=${other}]`).click();
  assert.ok(await page.locator(`.cmd[data-is=${other}]`).isVisible() && !await page.locator(`.cmd[data-is=${mine}]`).isVisible());
  // Without the right to write to the clipboard (or without https) the line is marked instead
  const line = page.locator(`.cmd[data-is=${other}]`), copy = line.locator("button"), says = await copy.textContent();
  await page.evaluate(() => Object.defineProperty(navigator, "clipboard", { configurable: true, value: { writeText: async t => { window.got = t; } } }));
  await copy.click();
  assert.equal(await page.evaluate(() => window.got), await line.locator("code").textContent());
  await page.waitForFunction(([b, t]) => document.querySelector(b).textContent === t, [`.cmd[data-is=${other}] button`, says]);
  await page.evaluate(() => Object.defineProperty(navigator, "clipboard", { configurable: true, value: { writeText: async () => { throw new Error("no"); } } }));
  await copy.click();
  assert.equal(await page.evaluate(() => getSelection().toString()), await line.locator("code").textContent());
}
await browser.close();
console.log("Website: ok");
