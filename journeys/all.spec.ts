// Every app: its Start page with no file, an example from Ctrl K (in a Paperboat window, read-only, Copy gives a
// folder of your own), and Settings' dropdowns.
import {execFileSync} from 'node:child_process';
import {accessSync, constants, existsSync, mkdirSync} from 'node:fs';
import {join} from 'node:path';
import {
  browserLog,
  examples,
  expect,
  knownBug,
  label,
  needsMachineToItself,
  pick,
  root,
  shot,
  test,
  treeFile,
  windowAt,
  type App,
} from './lib.ts';
import type {ElectronApplication, Page} from '@playwright/test';

/** The example each app opens, and how a user would try to change it. */
const EXAMPLE: Record<App, {name: string; id: string; edit: (page: Page) => Promise<void>}> = {
  julix: {name: '01 Numerics', id: 'julix/01-numerics', edit: p => p.getByRole('treeitem', {name: 'main.jl'}).click()},
  malachite: {name: 'Tank Lab', id: 'malachite/tank-lab', edit: async p => (await treeFile(p, 'start-here.md')).click()},
  articula: {name: '01 First-order decay', id: 'modelica/01-decay', edit: p => p.getByRole('treeitem', {name: /Decay/}).first().click()},
  simplicial: {name: '01 Smart Thermostat', id: 'simplicial/01-smart-thermostat-python', edit: async () => {}},
};

const app = () => test.info().project.metadata.app as App;
// Simplicial's stations are found on the machine's station ports: never next to a desktop's own (lib.ts)
test.beforeEach(() => {
  if (app() === 'simplicial') needsMachineToItself();
});
/** Simplicial up to beta.13: its windows wait on "Connecting to the station" and never draw (simplicial#88). */
const noStationPage = () =>
  app() === 'simplicial' &&
  knownBug('simplicial#88', 'every Simplicial window waits on "Connecting to the station"', {simplicial: '0.1.0-beta.13'});
const example = /[?&]example=/;

/** Simplicial starts on its station picker: the user picks the station there (on a fresh install, the scratchpad
 *  Simplicial started), then has the app's window. The other apps are there at once. The stations are options of a
 *  listbox up to Simplicial 0.13, and buttons in a region of the same name from 0.14. */
async function started(page: Page) {
  if (app() !== 'simplicial') return page;
  const option = page.getByRole('listbox', {name: 'Stations'}).getByRole('option');
  await page.getByRole('region', {name: 'Stations'}).getByRole('button').or(option).first().click();
  await expect(page.getByRole('menubar')).toBeVisible({timeout: 60_000});
  return page;
}

/** Ctrl K › Open example: <name>; where it opened (Launcher window, or sent to the browser). */
async function openExample(launcher: ElectronApplication, page: Page) {
  const since = browserLog().length;
  await page.keyboard.press('Control+K');
  await page.keyboard.type('Open example');
  await page.getByRole('option', {name: `Open example: ${EXAMPLE[app()].name}`}).click();
  return windowAt(launcher, example, {since, title: label(app())});
}

test('with no file, the app opens on its Start page', async ({open}, info) => {
  const page = await open(app());
  if (app() === 'simplicial') {
    noStationPage();
    const picker = page.getByRole('dialog', {name: 'Choose a station'});
    await expect(picker).toBeVisible();
    await expect(picker.getByRole('button', {name: /Open .*\.pst/})).toBeVisible();
  } else {
    await expect(page.getByRole('heading', {name: 'Open something to work on'})).toBeVisible({timeout: 60_000});
    await expect(page.getByText('Nothing opened yet')).toBeVisible();
  }
  await shot(page, info);
});

test('Ctrl K › Open example opens it in a Paperboat window, never the browser', async ({open, launcher}, info) => {
  noStationPage();
  const page = await started(await open(app()));
  const {page: ex, viaBrowser} = await openExample(launcher, page);
  await shot(ex, info);
  knownBug('paperboat#98', 'with no /usr/bin/paperboat-launcher the CLI sends the example to the browser', {paperboat: '0.2.0-beta.12'});
  expect(viaBrowser, `sent to the browser: ${browserLog()}`).toBe(false);
});

test('an example is read-only: the banner says so, an edit is refused, Copy gives a folder of your own', async ({open, launcher}, info) => {
  const {id} = EXAMPLE[app()];
  noStationPage();
  const ex = (await openExample(launcher, await started(await open(app())))).page;
  const banner = ex.getByRole('note', {name: /an example/});
  await expect(banner).toContainText('read-only');

  await EXAMPLE[app()].edit(ex);
  if (app() === 'malachite') await ex.locator('.pm-doc, .note .cm-content').first().waitFor(); // the note drawn
  // one mode's note (malachite#141): nothing to type in, and typing changes nothing
  const doc = ex.locator('.pm-doc').first();
  if (await doc.count()) {
    await expect(doc).toHaveAttribute('contenteditable', 'false');
    await doc.click();
    await ex.keyboard.type('changed');
    await ex.keyboard.press('Control+S');
  }
  // the editor in view: Articula also draws the one of the tab behind the diagram, hidden
  const code = ex.locator('.cm-content').filter({visible: true}).first();
  if (await code.count()) {
    await expect(code).toHaveAttribute('aria-readonly', 'true');
    await code.click();
    await ex.keyboard.type('changed');
    await ex.keyboard.press('Control+S');
  }
  await shot(ex, info, 'example');
  const dirty = execFileSync('git', ['status', '--porcelain', '--', id], {cwd: examples, encoding: 'utf8'});
  expect(dirty, 'the example in the checkout changed').toBe('');

  // Copy: into the folder the system's dialog picks
  const to = join(root, 'work', 'copies', app());
  mkdirSync(to, {recursive: true});
  await pick(launcher, to);
  const before = new Set(launcher.windows()),
    since = browserLog().length;
  await banner.getByRole('button', {name: /^Copy/}).click();
  const copy = join(to, id.split('/').pop()!);
  await expect.poll(() => existsSync(copy), {message: `no copy at ${copy}`, timeout: 90_000}).toBe(true);
  accessSync(copy, constants.W_OK);
  // the copy opens as a folder of the user's: no banner there
  const {page} = await windowAt(launcher, /127\.0\.0\.1:\d+\/(?!.*example=)/, {since, title: label(app()), timeout: 60_000, old: before});
  await expect(page.getByRole('note', {name: /an example/})).toHaveCount(0);
  await shot(page, info, 'copy');
});

test('Settings: every dropdown shows a chevron and opens a menu', async ({open}, info) => {
  noStationPage();
  const page = await started(await open(app()));
  await page.getByRole('menubar').getByRole('menuitem', {name: 'File', exact: true}).click();
  await page.getByRole('menuitem', {name: /^Settings…/}).click();
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await expect(settings).toBeVisible();
  const pages = settings.getByRole('navigation').getByRole('button');
  let seen = 0;
  for (let i = 0; i < (await pages.count()); i++) {
    await pages.nth(i).click();
    // the kit's Select, and any native <select> left in a pane
    const selects = settings.locator('button.select, select');
    for (let j = 0; j < (await selects.count()); j++) {
      const s = selects.nth(j);
      if (!(await s.isVisible()) || (await s.isDisabled()) || (await s.getAttribute('aria-readonly')) === 'true') continue;
      seen++;
      const name = `${await pages.nth(i).innerText()} › ${(await s.getAttribute('aria-label')) ?? (await s.innerText())}`;
      if (await s.evaluate(e => e.tagName === 'SELECT')) {
        // a native one: its chevron is the well's background image; the system draws its menu
        expect(await s.evaluate(e => getComputedStyle(e).backgroundImage), `${name}: no chevron`).not.toBe('none');
        continue;
      }
      await expect(s.locator('.chev'), `${name}: no chevron`).toBeVisible();
      await s.click();
      await expect(page.getByRole('menu', {name: (await s.getAttribute('aria-label')) ?? undefined}), `${name}: no menu`).toBeVisible();
      if (seen === 1) await shot(page, info, 'menu');
      await page.keyboard.press('Escape');
      await expect(page.getByRole('menu')).toHaveCount(0);
    }
  }
  // the code editors' Settings have the Editor page's (Keys, Theme, Font…); Simplicial's has none to check
  if (app() !== 'simplicial') expect(seen, 'Settings has no dropdown at all').toBeGreaterThan(0);
  await shot(page, info);
});
