// Simplicial and Julix together: k = 2.5 typed in Julix shows in Simplicial with no station running (From Julix: without
// a station a flow's blocks are unknown, so nothing binds); a flow on a station lists k in its variable dropdown, a
// mouse click binds it, and a run uses it.
// Both apps find each other through /tmp/paperboat-runtime, shared by every Paperboat on the machine: with another
// Paperboat's apps there, these fail saying so (or are left out with JOURNEYS_SKIP=together), never reach into them.
import {existsSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import type {ElectronApplication, Page, TestInfo} from '@playwright/test';
import {
  browserLog,
  env,
  examples,
  expect,
  needsMachineToItself,
  openFolder,
  root,
  sh,
  shot,
  stopAll,
  test,
  treeFile,
  windowAt,
  type App,
  atMost,
  versionOf,
} from './lib.ts';
import {alive, grace, list, running, steady} from './running.ts';

const FLOW = {
  paperboat: 1,
  station: {name: 'scratchpad'},
  flow: {
    nodes: [
      {id: 'c1', type: 'constant', params: {}, pos: [0, 0]},
      {id: 'd1', type: 'display', params: {}, pos: [200, 0]},
    ],
    edges: [{from: ['c1', 'y'], to: ['d1', 'in']}],
  },
  run: {duration: 0.2},
};

/** Julix with k = 2.5 in its console, on the flow's folder; then Simplicial on that folder, as `paperboat app open
 *  simplicial <folder>` opens it. */
async function julixThenSimplicial(launcher: ElectronApplication, open: (app: App) => Promise<Page>, info: TestInfo) {
  needsMachineToItself();
  const lab = join(root, 'work', 'together');
  mkdirSync(lab, {recursive: true});
  writeFileSync(join(lab, 'live.psf'), `${JSON.stringify(FLOW, null, 2)}\n`);
  const julix = await openFolder(launcher, await open('julix'), lab);
  const input = julix.getByRole('textbox', {name: 'Julia expression'});
  await input.fill('k = 2.5');
  await input.press('Enter');
  // a new folder's first Julia session installs JulixPlot first (minutes when the package folder is cold)
  await expect(julix.getByRole('region', {name: 'Workspace'})).toContainText('2.5', {timeout: 600_000});
  await shot(julix, info, 'julix');
  return lab;
}

/** c1's value field, ↓ for its list of variables, k picked by mouse: bound. */
async function bindK(page: Page, info: TestInfo) {
  await page.locator('.react-flow__node[data-id="c1"] .plate').dblclick();
  const field = page.locator('.react-flow__node[data-id="c1"] [aria-label="value"]');
  await field.click();
  await page.keyboard.press('ArrowDown');
  const k = page.locator('.param-hint').filter({has: page.locator('b', {hasText: /^k$/})});
  await expect(k).toBeVisible({timeout: 60_000});
  await shot(page, info, 'dropdown');
  await k.click(); // by mouse
  await expect(field).toHaveValue('k');
  await page.keyboard.press('Enter');
  await page.keyboard.press('Escape');
}

test('k = 2.5 in Julix shows in Simplicial with no station running', async ({open, launcher}, info) => {
  test.setTimeout(900_000);
  const lab = await julixThenSimplicial(launcher, open, info);
  const since = browserLog().length;
  sh(['app', 'open', 'simplicial', lab], 60_000);
  const {page} = await windowAt(launcher, /127\.0\.0\.1:\d+/, {
    since,
    title: 'Simplicial',
    timeout: 60_000,
    old: new Set(launcher.windows()),
  });
  // Simplicial 0.19+ starts and keeps its own scratchpad for every window (and Paperboat 0.21.1+ lists stations in
  // `session list`), so only older Simplicial starts with no scratchpad. Here the flow itself opens without a station
  // (?nostation=1), and no other station runs.
  if (atMost(versionOf('simplicial'), '0.18.999')) expect(sh(['session', 'list']), 'a station runs').not.toMatch(/scratchpad/);
  // the flow without a station: what its splash's "Open without a station" opens
  await page.goto(new URL('/?open=:live.psf&nostation=1', page.url()).href);
  // without a station a flow's blocks are unknown (no params to bind): k is listed From Julix, read-only
  const fromJulix = page.locator('.var-group[aria-label="From Julix"]');
  await expect(fromJulix).toContainText('k', {timeout: 60_000});
  await expect(fromJulix).toContainText('2.5');
  if (!atMost(versionOf('paperboat'), '0.20.999'))
    expect(
      (await list('station.list')).filter(s => s.state !== 'failed' && s.name !== 'scratchpad'),
      'another station runs',
    ).toEqual([]);
  await page.getByRole('button', {name: /^Notifications/}).click();
  await expect(page.locator('.popover.notifications')).toContainText('Opened live.psf without a station');
  await page.keyboard.press('Escape');
  await shot(page, info);
});

test("a flow opened on a station lists Julix's k in its variable dropdown, a mouse click binds it, a run uses it", async ({
  open,
  launcher,
}, info) => {
  test.setTimeout(900_000);
  const lab = await julixThenSimplicial(launcher, open, info);
  const since = browserLog().length;
  // `paperboat open` of a flow asks for a window on it and returns; the page finds or starts the station (simplicial#149)
  sh(['open', join(lab, 'live.psf')]);
  const {page} = await windowAt(launcher, /[?&](open|station)=/, {since, title: 'Simplicial', timeout: 120_000});
  // k comes from Julix a moment after the window: the field's list asked for before then stays without it
  await expect(page.locator('.var-group[aria-label="From Julix"]')).toContainText('2.5', {timeout: 60_000});
  await bindK(page, info);
  await page.keyboard.press('Control+r');
  await expect(page.locator('.run-status.status-done')).toBeVisible({timeout: 120_000});
  await expect(page.locator('.display output')).toHaveText('2.5');
  await shot(page, info);
});

test('My Hub: knobs.jl run in Julix shows drive and tone_hz in Simplicial with no station', async ({open, launcher}, info) => {
  test.setTimeout(900_000);
  needsMachineToItself();
  const pedal = join(examples, 'hubs/my-hub/pedal');
  const julix = await openFolder(launcher, await open('julix'), join(examples, 'hubs/my-hub'));
  await (await treeFile(julix, 'pedal/knobs.jl')).click();
  await julix.locator('.cm-content').first().waitFor();
  await julix.keyboard.press('F5');
  await expect(julix.getByRole('region', {name: 'Workspace'})).toContainText('tone_hz', {timeout: 600_000});
  const since = browserLog().length;
  sh(['app', 'open', 'simplicial', pedal], 60_000);
  const {page} = await windowAt(launcher, /127\.0\.0\.1:\d+/, {
    since,
    title: 'Simplicial',
    timeout: 60_000,
    old: new Set(launcher.windows()),
  });
  await page.goto(new URL('/?open=:tone.psf&nostation=1', page.url()).href);
  const fromJulix = page.locator('.var-group[aria-label="From Julix"]');
  await expect(fromJulix).toContainText('drive', {timeout: 60_000});
  await expect(fromJulix).toContainText('tone_hz');
  await shot(page, info);
});

// These two journeys exercise direct launches. Set the click policy before Julix starts,
// after the worker's launcher fixture has reset the private profile.
const direct = test.extend({
  open: async ({open}, use) => {
    const settings = join(env.PAPERBOAT_HOME, 'settings.json');
    const was = existsSync(settings) ? readFileSync(settings, 'utf8') : null;
    const original = was === null ? {version: 1} : JSON.parse(was);
    try {
      writeFileSync(settings, JSON.stringify({...original, otherFiles: 'app', open: 'morph'}));
      await use(open);
    } finally {
      if (was === null) rmSync(settings, {force: true});
      else writeFileSync(settings, was);
    }
  },
});

direct('a .md clicked in Julix turns the window into Malachite; New window opens a second window', async ({open, launcher}, info) => {
  test.setTimeout(300_000);
  const lab = join(root, 'work', 'morph');
  mkdirSync(join(lab, '.paperboat'), {recursive: true});
  writeFileSync(join(lab, '.paperboat', 'hub.toml'), 'id = "h_morphjourney"\nname = "morph"\nschema = 3\n');
  writeFileSync(join(lab, 'step.md'), '# Step response\n\nThe tank settles in 40 s.\n');
  writeFileSync(join(lab, 'fit.jl'), 'k = 2.5\n');
  const julix = await openFolder(launcher, await open('julix'), lab);
  const windows = launcher.windows().length;
  await julix.getByRole('treeitem', {name: /^step\.md/}).click();
  // the same window, now Malachite's page at the file, the note shown
  await expect.poll(() => julix.url(), {timeout: 60_000}).toMatch(/^http:\/\/127\.0\.0\.1:\d+\/\?open=step\.md/);
  await expect(julix).toHaveTitle(/Malachite/, {timeout: 60_000});
  await expect(julix.getByRole('region', {name: 'Note'})).toContainText('The tank settles in 40 s', {timeout: 60_000});
  expect(launcher.windows()).toHaveLength(windows);
  await shot(julix, info, 'morphed');
  // the window's session is still Julix's (it serves Malachite's page now), and Julix's card says so until it ends: close
  // the window and stop it, as between journeys, or the second Open waits for a session that never ends (QA of 0.7.0, P4)
  await julix.close();
  await stopAll();

  // Keep the direct click policy and change only the window choice.
  const settings = join(env.PAPERBOAT_HOME, 'settings.json');
  writeFileSync(settings, JSON.stringify({...JSON.parse(readFileSync(settings, 'utf8')), open: 'window'}));
  const second = await openFolder(launcher, await open('julix'), lab);
  const old = new Set(launcher.windows()),
    since = browserLog().length;
  await second.getByRole('treeitem', {name: /^step\.md/}).click();
  const {page} = await windowAt(launcher, /127\.0\.0\.1:\d+\/\?open=step\.md/, {since, title: 'Malachite', timeout: 60_000, old});
  expect(second.url()).not.toMatch(/open=step\.md/); // Julix stays in its window
  await shot(page, info, 'new-window');
});

// The hub's files and the way back (paperboat-ui#129): Julix opens a .psf, the window becomes Simplicial (morph mode);
// the well's Files key opens the hub tree over the bay (Simplicial has no Files panel); Alt Left goes back to Julix
// through the morph; Switch app… (Alt A) lists Simplicial, still running on the folder, and takes the window there again.
direct('Julix → Simplicial by a .psf, the hub tree, Alt Left back to Julix, Alt A to Simplicial again', async ({open, launcher}, info) => {
  test.setTimeout(300_000);
  needsMachineToItself();
  const lab = join(root, 'work', 'hub-files');
  mkdirSync(lab, {recursive: true});
  writeFileSync(join(lab, 'live.psf'), `${JSON.stringify(FLOW, null, 2)}\n`);
  writeFileSync(join(lab, 'fit.jl'), 'k = 2.5\n');
  writeFileSync(join(lab, 'step.md'), '# Step\n');
  const page = await openFolder(launcher, await open('julix'), lab);
  const windows = launcher.windows().length;
  await page.getByRole('treeitem', {name: /^live\.psf/}).click();
  // Simplicial's page at the file; once it has the file there it may say its station instead (?station=…)
  await expect.poll(() => page.url(), {timeout: 60_000}).toMatch(/^http:\/\/127\.0\.0\.1:\d+\/\?(open=live\.psf|station=)/);
  await expect(page).toHaveTitle(/Simplicial/, {timeout: 60_000});
  await expect(page.locator('.pg-flow .sum')).toContainText('live.psf', {timeout: 120_000});
  expect(launcher.windows()).toHaveLength(windows);

  // the well's Files key: the hub tree over the bay, every file of the folder in it
  await page.getByRole('button', {name: 'Files', exact: true}).click();
  const tree = page.locator('.hub-fly');
  await expect(tree.getByRole('treeitem', {name: /^fit\.jl/})).toBeVisible({timeout: 30_000});
  await expect(tree.getByRole('treeitem', {name: /^step\.md/})).toBeVisible();
  await shot(page, info, 'tree');
  await page.keyboard.press('Escape');
  await expect(tree).toHaveCount(0);

  // Alt Left: back to Julix through the morph, its Files there
  await page.locator('.pg-flow .sum').click();
  await page.keyboard.press('Alt+ArrowLeft');
  await expect(page).toHaveTitle(/Julix/, {timeout: 60_000});
  await expect(page.getByRole('treeitem', {name: /^fit\.jl/})).toBeVisible({timeout: 60_000});
  // its card has landed: a switch that begins before stops with an error in the apps published so far (paperboat-ui#658)
  await expect(page.locator('.morph')).toHaveCount(0);
  await shot(page, info, 'back');

  // Alt A: Simplicial runs on this folder; choosing it takes the window there
  await page.keyboard.press('Alt+a');
  await page.locator('.search-row', {hasText: 'Simplicial'}).first().click();
  await expect(page).toHaveTitle(/Simplicial/, {timeout: 60_000});
  expect(launcher.windows()).toHaveLength(windows);
  await shot(page, info, 'switched');
});

// A Simplicial window switched to another app finds its session as it left it, for Settings' keepMinutes; one that
// stays away loses it, with all it started.
// (`open` is asked for only for the settings it sets: a click on another app's file switches the window to that app)
direct(
  'a Simplicial window switched to Malachite comes back to the same processes; staying away ends them',
  async ({launcher, open: _direct}) => {
    test.skip(
      atMost(versionOf('paperboat'), '0.20.999') || atMost(versionOf('simplicial'), '0.18.999'),
      'Paperboat 0.20 and Simplicial 0.18 and before hold nothing',
    );
    test.setTimeout(600_000);
    needsMachineToItself();
    const lab = join(root, 'work', 'switched');
    mkdirSync(join(lab, '.paperboat'), {recursive: true}); // a hub: Malachite works in one
    writeFileSync(join(lab, '.paperboat', 'hub.toml'), 'id = "h_switched"\nname = "switched"\nschema = 3\n');
    writeFileSync(join(lab, 'step.md'), '# Step\n'); // Malachite's: a click on it turns the window into Malachite
    sh(['hub', 'add', lab]); // in the list: the apps open a hub that is in it
    const since = browserLog().length,
      old = new Set(launcher.windows());
    sh(['app', 'open', 'simplicial', lab], 120_000);
    const {page} = await windowAt(launcher, /127\.0\.0\.1:\d+/, {since, title: 'Simplicial', timeout: 120_000, old});
    await expect.poll(async () => (await running()).length, {timeout: 120_000}).toBeGreaterThan(0);
    const before = await steady();
    const [mine] = await list('session.list');
    const toMalachite = async () => {
      await expect(page.locator('.morph')).toHaveCount(0); // the card has landed (paperboat-ui#658)
      const note = page.locator('.hub-fly').getByRole('treeitem', {name: /^step\.md/});
      if (!(await note.isVisible())) await page.getByRole('button', {name: 'Files', exact: true}).click();
      await note.click();
      await expect(page).toHaveTitle(/Malachite/, {timeout: 60_000});
    };

    await toMalachite();
    await grace();
    expect(before.filter(pid => !alive(pid))).toEqual([]);
    await expect(page.locator('.morph')).toHaveCount(0);
    await page.evaluate(() => (document.activeElement as HTMLElement | null)?.blur()); // Alt Left in the note would be the note's
    await page.keyboard.press('Alt+ArrowLeft');
    await expect(page).toHaveTitle(/Simplicial/, {timeout: 60_000});
    expect(new URL(page.url()).port).toBe(String(mine!.port));
    expect(before.filter(pid => !alive(pid))).toEqual([]);
    expect((await list('session.list')).find(s => s.port === mine!.port)?.pid).toBe(mine!.pid);

    const settings = join(env.PAPERBOAT_HOME, 'settings.json');
    writeFileSync(settings, JSON.stringify({...JSON.parse(readFileSync(settings, 'utf8')), keepMinutes: 0.25}));
    await toMalachite();
    await expect
      .poll(
        async () => ({
          session: (await list('session.list')).filter(s => s.port === mine!.port).length,
          processes: before.filter(alive),
        }),
        {timeout: 90_000},
      )
      .toEqual({session: 0, processes: []});
    await page.close();
    await stopAll();
  },
);
