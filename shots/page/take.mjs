// take.mjs <picture name> <out folder>: the page of the link that server-hub/up.sh page left, with Tomas's name typed
import {createRequire} from 'node:module';
import {readFileSync} from 'node:fs';

const {chromium} = createRequire(`${process.env.PBD_ENV}/shots/package.json`)('playwright-core');
const [name, out] = process.argv.slice(2);
const d = `${process.env.HOME}/.server-hub`;
const port = readFileSync(`${d}/port`, 'utf8').trim();
const browser = await chromium.launch({
  executablePath: process.env.SHOTS_CHROME,
  args: [`--host-resolver-rules=MAP furuta-lab.tail1234.ts.net 127.0.0.1:${port}`],
});
for (const scheme of ['light', 'dark']) {
  const context = await browser.newContext({
    viewport: {width: 1100, height: 800},
    deviceScaleFactor: 2,
    colorScheme: scheme,
    ignoreHTTPSErrors: true,
  });
  const page = await context.newPage();
  await page.goto(readFileSync(`${d}/link`, 'utf8').trim());
  await page.getByLabel('Your name').fill('Tomas');
  await page.evaluate(() => document.activeElement.blur());
  await page.mouse.move(0, 0);
  await page.waitForTimeout(1000);
  // the card: the nearest box around the button that has a border
  const card = page.locator('xpath=//button[normalize-space()="Join"]/ancestor::*').filter({has: page.locator('input')});
  const box = await card.evaluateAll(all => {
    const e =
      all.reverse().find(x => parseFloat(getComputedStyle(x).borderTopWidth) > 0 || getComputedStyle(x).boxShadow !== 'none') ?? all.at(-1);
    const r = e.getBoundingClientRect();
    return {
      x: r.x,
      y: r.y,
      width: r.width,
      height: r.height,
      radius: parseFloat(getComputedStyle(e).borderTopLeftRadius),
      name: `${e.tagName}.${e.className}`,
    };
  });
  await page.screenshot({path: `${out}/${name}-${scheme}.raw.png`, clip: box});
  console.log(box.name, box.width, box.height, box.radius);
  await context.close();
}
await browser.close();
