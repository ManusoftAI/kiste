// The browser of these tests. COVERAGE=<folder>: also notes which parts of the scripts have run, see tests/coverage.sh
import {randomUUID} from "node:crypto";
import {writeFileSync} from "node:fs";
import {chromium as browser} from "playwright";

const FOLDER = process.env.COVERAGE;

async function counted(...how) {
  const b = await browser.launch(...how), open = new Set(), newContext = b.newContext.bind(b), closeAll = b.close.bind(b);
  b.newContext = async (...how) => {   // newPage of the browser comes along here, too
    const context = await newContext(...how), newPage = context.newPage.bind(context);
    context.newPage = async () => {
      const page = await newPage(), close = page.close.bind(page);
      await page.coverage.startJSCoverage({resetOnNavigation: false});
      const save = async () => { if (open.delete(save)) writeFileSync(`${FOLDER}/js-${randomUUID()}.json`, JSON.stringify(await page.coverage.stopJSCoverage())); };
      open.add(save);
      page.close = async (...how) => { await save(); return close(...how); };
      return page;
    };
    return context;
  };
  b.close = async () => { for (const save of [...open]) await save(); return closeAll(); };
  return b;
}

export const chromium = FOLDER ? {launch: counted} : browser;
