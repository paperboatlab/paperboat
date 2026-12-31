// drive.mjs <address> <step>…: a few steps in an app, in a browser with no window, before the Launcher is pictured.
// Steps: open:<file name> (click it in Files), press:<key>, done (until every run has ended), running (until one runs),
// wait:<seconds>, shot:<name> (the window, light and dark, as base64 text in <name>-light.b64 and <name>-dark.b64)
import {writeFileSync} from 'node:fs';
import {createRequire} from 'node:module';

const {chromium} = createRequire(`${process.env.PBD_ENV}/shots/package.json`)('playwright-core');
const [url, ...steps] = process.argv.slice(2);
const browser = await chromium.launch({executablePath: process.env.SHOTS_CHROME});
const page = await browser.newPage({viewport: {width: 1440, height: 900}});
await page.goto(url);
const runs = test => page.waitForFunction(test, null, {timeout: 240_000, polling: 1000});
for (const step of steps) {
  const [kind, value] = [step.split(':', 1)[0], step.slice(step.indexOf(':') + 1)];
  if (kind === 'open') {
    await page.getByText(value, {exact: true}).first().click();
    await page.locator('.cm-content').first().waitFor();
  } else if (kind === 'press') await page.keyboard.press(value);
  else if (kind === 'done')
    await runs(async () => {
      const r = await (await fetch('/api/runs')).json();
      return r.length > 0 && r.every(x => x.state === 'done' || x.state === 'failed');
    });
  else if (kind === 'running') await runs(async () => (await (await fetch('/api/runs')).json()).some(x => x.state === 'running'));
  else if (kind === 'shot') {
    // off what was clicked last, or its tooltip is photographed with the window
    await page.mouse.move(120, 600);
    await page.waitForTimeout(1000);
    for (const colorScheme of ['light', 'dark']) {
      await page.emulateMedia({colorScheme});
      await page.waitForTimeout(2000);
      writeFileSync(`${value}-${colorScheme}.b64`, (await page.screenshot()).toString('base64'));
    }
  } else if (kind === 'wait') await page.waitForTimeout(Number(value) * 1000);
}
await browser.close();
