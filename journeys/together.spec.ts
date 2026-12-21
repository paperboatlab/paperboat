// Simplicial and Julix together: k = 2.5 typed in Julix shows in Simplicial with no station running (From Julix: without
// a station a flow's blocks are unknown, so nothing binds); a flow on a station lists k in its variable dropdown, a
// mouse click binds it, and a run uses it.
// Both apps find each other through /tmp/paperboat-runtime, shared by every Paperboat on the machine: with another
// Paperboat's apps there, these fail saying so (or are left out with JOURNEYS_SKIP=together), never reach into them.
import {spawn} from 'node:child_process';
import {existsSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import type {ElectronApplication, Page, TestInfo} from '@playwright/test';
import {
  atMost,
  bin,
  browserLog,
  env,
  examples,
  expect,
  knownBug,
  needsMachineToItself,
  openFolder,
  root,
  sh,
  shot,
  stopAll,
  test,
  treeFile,
  versionOf,
  windowAt,
  type App,
} from './lib.ts';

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
  expect(sh(['session', 'list']), 'a station runs').not.toMatch(/scratchpad/);
  // the flow without a station: what its splash's "Open without a station" opens
  await page.goto(new URL('/?open=:live.psf&nostation=1', page.url()).href);
  // a Simplicial before simplicial#97 keeps its records in /tmp/paperboat-runtime only, and a Julix after it (julix#66)
  // reads that dir only without a runtime dir of its own, which the journeys give every app (a desktop has none, so
  // the pair meets there). The same Julix and a Simplicial with #97 meet in the runtime dir.
  if (!atMost(versionOf('julix'), '0.1.0-beta.14'))
    knownBug('simplicial#97', 'a Julix after julix#66 reads no /tmp records with its own PAPERBOAT_RUNTIME_DIR', {
      simplicial: '0.1.0-beta.14',
    });
  // without a station a flow's blocks are unknown (no params to bind): k is listed From Julix, read-only
  const fromJulix = page.locator('.var-group[aria-label="From Julix"]');
  await expect(fromJulix).toContainText('k', {timeout: 60_000});
  await expect(fromJulix).toContainText('2.5');
  await shot(page, info);
});

test("a flow opened on a station lists Julix's k in its variable dropdown, a mouse click binds it, a run uses it", async ({
  open,
  launcher,
}, info) => {
  test.setTimeout(900_000);
  const lab = await julixThenSimplicial(launcher, open, info);
  const since = browserLog().length;
  // simplicial#92 (no scratchpad found) is fixed in beta.16; the command now serves the station but opens no window
  knownBug('simplicial#149', '`paperboat open <flow>.psf` serves the scratchpad but opens no Simplicial window in the release install');
  // `paperboat open` serves the station in the foreground, as in a terminal: it runs beside the journey, and goes
  // with its process group when the journey ends
  const opener = spawn(bin, ['open', join(lab, 'live.psf')], {env, detached: true, stdio: 'ignore'});
  try {
    const {page} = await windowAt(launcher, /[?&](open|station)=/, {since, title: 'Simplicial', timeout: 120_000});
    await bindK(page, info);
    await page.keyboard.press('r');
    await expect(page.locator('.run-status.status-done')).toBeVisible({timeout: 120_000});
    await expect(page.locator('.display output')).toHaveText('2.5');
    await shot(page, info);
  } finally {
    try {
      process.kill(-opener.pid!);
    } catch {}
  }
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
  // The hub's settings under both names: a Malachite reads the folder of its own generation only (`.malachite/` up to 0.13,
  // `.paperboat/` from 0.14) and takes the other for nothing, so the folder is a hub to whichever is installed. Test data, not
  // a compatibility of any app: the old name goes once every app these journeys install reads `.paperboat/`.
  for (const dot of ['.malachite', '.paperboat']) {
    mkdirSync(join(lab, dot), {recursive: true});
    writeFileSync(join(lab, dot, 'hub.toml'), 'id = "h_morphjourney"\nname = "morph"\nschema = 3\n');
  }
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
  // in Simplicial 0.4.1 (simplicial#417, the kit at 2c6d8fe), its first release since
  knownBug('paperboat-ui#129', 'the hub tree, Switch app… and Back through a morph are newer than this Simplicial', {
    simplicial: '0.3.0',
  });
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
  await shot(page, info, 'back');

  // Alt A: Simplicial runs on this folder; choosing it takes the window there
  await page.keyboard.press('Alt+a');
  await page.locator('.search-row', {hasText: 'Simplicial'}).first().click();
  await expect(page).toHaveTitle(/Simplicial/, {timeout: 60_000});
  expect(launcher.windows()).toHaveLength(windows);
  await shot(page, info, 'switched');
});
