// Prints every page made by manual.py as a PDF. Fails if a text runs into the footer.
import { readdirSync } from "node:fs";
import { chromium } from "playwright";
const browser = await chromium.launch();
await Promise.all(readdirSync("/out").filter((f) => f.endsWith(".html")).map(async (file) => {
  const p = await browser.newPage();
  await p.goto(`file:///out/${file}`);
  const broken = await p.evaluate(async () => {
    await document.fonts.ready;
    return [...document.images].filter((i) => !i.naturalWidth).length + (document.fonts.check("12px Inter") ? 0 : 1);
  });
  const room = await p.evaluate(() => [...document.querySelectorAll(".page")].map((page) => {
    const foot = page.querySelector(".foot");
    const low = Math.max(...[...page.children].filter((e) => e !== foot).map((e) => e.getBoundingClientRect().bottom));
    return Math.round((foot.getBoundingClientRect().top - low) / 3.78);
  }));
  console.log(`${file.replace(".html", ".pdf")}: ${room.length} pages, room above the footer: ${room.join(", ")} mm`);
  if (broken) { console.error(`${file}: a picture or the font is missing`); process.exitCode = 1; }
  if (room.length > 5 || room.some((mm) => mm < 1)) { console.error(`${file}: too long`); process.exitCode = 1; }
  await p.pdf({ path: `/out/${file.replace(".html", ".pdf")}`, preferCSSPageSize: true, printBackground: true });
}));
await browser.close();
