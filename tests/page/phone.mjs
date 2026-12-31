// The page of `kiste phone`: copies the connection, offers both shortcuts, and hides the token from the address.
import assert from "node:assert";
import { readFileSync } from "node:fs";
import { chromium } from "./counted.mjs";

const URL = "http://kiste.test:10041/phone", browser = await chromium.launch();
async function open(locale, hash, userAgent) {
  const page = await (await browser.newContext({ locale, userAgent, viewport: { width: 390, height: 844 } })).newPage();
  await page.route(URL, r => r.fulfill({ contentType: "text/html", body: readFileSync("phone.html", "utf8") }));
  page.on("pageerror", e => { throw e; });
  await page.goto(URL + hash);
  return page;
}
for (const [locale, copied] of [["en-US", "Copied"], ["de-DE", "Kopiert"]]) {
  const page = await open(locale, "#tok123");
  assert.equal(page.url(), URL);
  await page.evaluate(() => document.addEventListener("copy", () => { window.got = document.activeElement.value; }));
  await page.locator("button").nth(1).click();
  assert.equal(await page.evaluate(() => window.got), "http://kiste.test:10041 tok123");
  assert.match(await page.locator("button").nth(1).textContent(), new RegExp(copied));
  assert.deepEqual(await page.locator("a").evaluateAll(a => a.map(x => x.getAttribute("href"))), ["/phone/Kiste.shortcut", "/phone/Kiste%20Text.shortcut"]);
  assert.ok(!(await page.content()).includes("tok123"));
  if (process.env.SHOT) await page.screenshot({ path: `${process.env.SHOT}/phone-${locale}.png`, fullPage: true });
}
const android = await open("de-DE", "#tok123", "Mozilla/5.0 (Linux; Android 16)");
assert.deepEqual([await android.locator("button").count(), await android.locator("a").count()], [1, 0]);   // it has no shortcuts
const chrome = await android.context().newCDPSession(android), asked = new Promise(r => chrome.on("Page.frameRequestedNavigation", e => r(e.url)));
await chrome.send("Page.enable");
await android.locator("button").click();
assert.equal(await asked, "kiste://connect?link=" + encodeURIComponent("http://kiste.test:10041#tok123"));
const empty = await open("en-US", "");
assert.equal(await empty.locator("a, button").count(), 0);
assert.match(await empty.textContent("main"), /kiste phone/);
await browser.close();
console.log("Page for the iPhone: ok");
