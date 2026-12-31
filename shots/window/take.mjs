// take.mjs <DevTools port of the Launcher> <picture name> <out folder>
// Julix is opened from its card, so its window is the Launcher's own, with what a browser tab lacks.
import {createRequire} from 'node:module';
import {execFileSync} from 'node:child_process';

const {chromium} = createRequire(`${process.env.PBD_ENV}/shots/package.json`)('playwright-core');
const [port, name, out] = process.argv.slice(2);
const browser = await chromium.connectOverCDP(`http://127.0.0.1:${port}`);
const context = browser.contexts()[0];
const launcher = context.pages()[0];

const opened = context.waitForEvent('page');
await launcher.locator('.app-julix').getByRole('button', {name: 'Open', exact: true}).click({timeout: 60000});
const app = await opened;
await app.getByText('~/pendulum').first().click({timeout: 60000});
await app.getByText('design.jl').first().waitFor({timeout: 60000});
// the console says that Julia starts with the first run, or that it is there already
await app
  .getByText(/Julia (starts with your first run|is ready)/)
  .first()
  .waitFor({timeout: 120000});
await app.waitForTimeout(3000);
// a notification that Julia is ready has to leave first
await app.getByText('Julia is ready', {exact: true}).waitFor({state: 'hidden', timeout: 60000});
await app.getByRole('button', {name: /^Folder: /}).click();

let over = null;
if (name === 'paperboat-open-hub-over-app') {
  // the Hubs window is a see-through window of its own, laid over the app's
  const window = context.waitForEvent('page');
  await app.getByRole('menuitem', {name: 'Connect to a hub…'}).click();
  over = await window;
  await over.getByText('Recent modifications').waitFor({timeout: 60000});
  await over.evaluate(() => document.activeElement?.blur());
}
await app.mouse.move(700, 860);

for (const scheme of ['light', 'dark']) {
  const file = `${out}/${name}-${scheme}.png`;
  await app.emulateMedia({colorScheme: scheme});
  await over?.emulateMedia({colorScheme: scheme});
  await app.waitForTimeout(2000);
  if (over) {
    await app.screenshot({path: file});
    await over.screenshot({path: `${file}.over.png`, omitBackground: true});
    execFileSync('magick', [file, `${file}.over.png`, '-composite', file]);
    execFileSync('rm', [`${file}.over.png`]);
  } else {
    // cut to the app's name, the menu and the files, from the window's left edge
    const parts = [app.getByText('Julix', {exact: true}).first(), app.getByText('plot.jl').first(), app.getByRole('menu')];
    const boxes = await Promise.all(parts.map(p => p.boundingBox()));
    const pad = 36;
    const x = 0;
    const y = Math.max(0, Math.min(...boxes.map(b => b.y)) - pad);
    const width = Math.max(...boxes.map(b => b.x + b.width)) + pad - x;
    const height = Math.max(...boxes.map(b => b.y + b.height)) + pad - y;
    await app.screenshot({path: file, clip: {x, y, width, height}});
  }
  console.log(file);
}
await browser.close();
