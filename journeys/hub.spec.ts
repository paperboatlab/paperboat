// My Hub, the beginner tutorial (hubs/my-hub/start-here.md): each app opens it read-only where it is, and each step of
// the tutorial works in it: Malachite's run card and its Copy (a table cell, a diagram box, a missing note created),
// Julix's script, Simplicial's Step flow on the scratchpad, Articula's Check and Simulate.
import {existsSync, mkdirSync, readFileSync, rmSync} from 'node:fs';
import {join} from 'node:path';
import type {Page} from '@playwright/test';
import {
  browserLog,
  examples,
  expect,
  hubOrOffer,
  importantFilesOnly,
  knownBug,
  label,
  needsMachineToItself,
  openFolder,
  pick,
  readView,
  root,
  sh,
  shot,
  test,
  treeFile,
  type App,
  windowAt,
} from './lib.ts';

const hub = join(examples, 'hubs/my-hub');
const app = () => test.info().project.metadata.app as App;
test.beforeEach(() => {
  if (app() === 'simplicial') needsMachineToItself();
});

/** The example's banner: read-only, with Copy. */
const banner = (page: Page) => page.getByRole('note', {name: /an example/});

test('My Hub opens read-only, and its tutorial step works', async ({open, launcher}, info) => {
  test.setTimeout(600_000);
  if (app() === 'simplicial') {
    // tutorial step 7: the Step flow on the scratchpad. Simplicial on the flow's folder, the flow opened by the page's
    // ?open= (it starts the scratchpad: simplicial#112); `paperboat open <flow>.psf` doesn't find it yet (simplicial#92)
    const since = browserLog().length;
    sh(['app', 'open', 'simplicial', join(hub, 'balcony')], 60_000);
    const {page} = await windowAt(launcher, /127\.0\.0\.1:\d+/, {
      since,
      title: 'Simplicial',
      timeout: 60_000,
      old: new Set(launcher.windows()),
    });
    await page.goto(new URL('/?open=:watering.psf', page.url()).href);
    await expect(banner(page)).toContainText('read-only', {timeout: 60_000});
    // Run is in the run notch from simplicial#204 (an older build has the key in its dock): focus on the notch's key opens
    // it. Not the pointer: from paperboat-ui#548 a press that comes as the pointer arrives only keeps the notch open
    const notch = page.getByRole('button', {name: 'Run controls'});
    if (await notch.count()) await notch.focus();
    await page.getByRole('button', {name: 'Run', exact: true}).click();
    await expect(page.locator('.run-status.status-done')).toBeVisible({timeout: 120_000});
    await page.getByRole('button', {name: /^Console/}).click();
    await expect(page.getByText(/all watered/).first()).toBeVisible();
    await shot(page, info);
    return;
  }

  // Articula's Files list the .mo files at the folder's top: it opens the pedal's folder
  const page = await openFolder(launcher, await open(app()), app() === 'articula' ? join(hub, 'pedal') : hub);
  const readOnly = async () => {
    // a Julix up to beta.17 refuses every write in another app's example, but shows no banner for it (julix#69)
    if (app() === 'julix')
      knownBug('julix#69', "a Malachite hub in the examples opens in Julix without the example's banner", {julix: '0.1.0-beta.17'});
    await expect(banner(page)).toContainText('read-only', {timeout: 60_000});
  };
  if (app() !== 'julix') await readOnly();

  if (app() === 'julix') {
    // tutorial step 6, Julix's half: knobs.jl runs (in the example's scratch copy), its variables in the Workspace
    await (await treeFile(page, 'pedal/knobs.jl')).click();
    await page.locator('.cm-content').first().waitFor();
    await page.keyboard.press('F5');
    const ws = page.getByRole('region', {name: 'Workspace'});
    await expect(ws).toContainText('tone_hz', {timeout: 600_000});
    await expect(ws).toContainText('drive');
    await shot(page, info);
    await readOnly();
  }

  if (app() === 'articula') {
    // tutorial step 8: ToneFilter.mo checks balanced and simulates
    await expect(async () => {
      await page.getByRole('treeitem').filter({hasText: 'ToneFilter'}).first().dblclick();
      await expect(page.getByText('No model open')).toHaveCount(0, {timeout: 3_000});
    }).toPass({timeout: 120_000});
    await page.getByRole('button', {name: 'Check', exact: true}).click();
    await expect(page.getByLabel('Equation and unknown balance')).toContainText('2 / 2', {timeout: 300_000}); // the balance itself (the old card's or the run notch's), not its live region
    await page.keyboard.press('Escape'); // the Console window the Check may have opened
    await page.keyboard.press('Control+r'); // Simulate (Ctrl R): its key is in the run notch since articula#100
    // the run reached its end: its card has the time and no word on how it stopped. Up to articula 0.11 a line said it; 0.13 dropped "as the model"
    const ended = page.getByRole('button', {name: /^Run 1 \d{1,2}:\d{2}(?: as the model)?$/});
    await expect(page.locator('.sim-status').filter({hasText: 'completed'}).or(ended)).toBeVisible({timeout: 300_000});
    await shot(page, info);
  }

  if (app() === 'malachite') {
    // step 1: the Files panel starts on the important files (every file in 0.7.2 only, malachite#451 and #476): Important
    // files hides the environment, and turned off (All files) shows it again. Both states, from either start.
    await expect(await treeFile(page, 'start-here.md')).toBeVisible();
    const environment = page.getByRole('treeitem', {name: 'Project.toml'});
    const was = await importantFilesOnly(page, true);
    await expect(environment).toHaveCount(0);
    await expect(await treeFile(page, 'start-here.md')).toBeVisible();
    await importantFilesOnly(page, false);
    await expect(environment).toBeVisible();
    await importantFilesOnly(page, was); // as it started
    // step 5: a run card (summary.py on survey.csv) runs in the example, and its output is cached
    await (await treeFile(page, 'uni/stats-hw2/hw2.md')).click();
    const card = page.getByRole('group', {name: /^Run card .*summary\.py$/});
    await card
      .getByRole('button', {name: /^(Run|Rerun)/})
      .first()
      .click(); // Rerun: a run of an older text, kept
    await expect(card.getByText(/r = -0\.744/)).toBeVisible({timeout: 300_000});
    await expect(card.getByText(/cached ·/)).toBeVisible();
    await shot(page, info, 'card');

    // step 9: Copy, then in the copy a table cell typed, a diagram box drawn, the missing reading-list created
    const to = join(root, 'work', 'copies', 'my-hub');
    rmSync(to, {recursive: true, force: true});
    mkdirSync(to, {recursive: true});
    await pick(launcher, to);
    const before = new Set(launcher.windows()),
      since = browserLog().length;
    await banner(page).getByRole('button', {name: /^Copy/}).click();
    const copy = join(to, 'my-hub');
    await expect.poll(() => existsSync(copy), {message: `no copy at ${copy}`, timeout: 90_000}).toBe(true);
    const {page: mine} = await windowAt(launcher, /127\.0\.0\.1:\d+\/(?!.*example=)/, {
      since,
      title: label('malachite'),
      timeout: 60_000,
      old: before,
    });
    await expect(banner(mine)).toHaveCount(0);
    // the copy has the example's hub settings under the name the examples checkout has: a Malachite of the other generation
    // asks to make it a hub, as of any folder of the user's, and is answered
    await hubOrOffer(mine);
    await (await treeFile(mine, 'start-here.md')).click();

    const grid = mine.locator('.cm-table table, .pm-grid table').first(); // Live's grid, or one mode's (malachite#141)
    const text = (await mine.locator('.note .cm-content, .pm-doc').first().boundingBox())!;
    await mine.mouse.move(text.x + text.width / 2, text.y + 200);
    await expect(async () => {
      // the editor draws the lines in view: scroll down to the table
      if (!(await grid.count())) await mine.mouse.wheel(0, 400);
      await expect(grid).toBeVisible({timeout: 1_000});
    }).toPass({timeout: 30_000});
    await grid.locator('td').first().click();
    await mine.keyboard.press('End');
    await mine.keyboard.type(' (done)');
    await expect
      .poll(() => readFileSync(join(copy, 'start-here.md'), 'utf8'), {message: 'the cell saved'})
      .toContain('| Numerics homework 4 (done) |');

    await readView(mine);
    await mine.locator('a.wl.miss, .pm-doc .miss', {hasText: 'reading-list'}).first().click(); // the link in the text: not written yet
    await expect.poll(() => existsSync(join(copy, 'reading-list.md')), {message: 'reading-list.md created', timeout: 30_000}).toBe(true);

    await (await treeFile(mine, 'pedal/pedal.md')).click();
    await mine.locator('.dg-fig').getByRole('button', {name: 'Edit'}).click();
    const surface = mine.locator('.dg-surf');
    await surface.getByText('6 shapes').waitFor();
    await surface.getByRole('button', {name: /^Box/}).click();
    await surface.locator('.dg-canvas').scrollIntoViewIfNeeded();
    const canvas = (await surface.locator('.dg-canvas').boundingBox())!;
    await mine.mouse.click(canvas.x + 60, canvas.y + canvas.height - 30); // empty canvas under Guitar in
    // the box's text: an input up to Malachite 0.5.0, a textarea from 0.5.1, where a plain Enter is a new line (malachite#395)
    const dg = surface.locator('.dg-in');
    await dg.fill('Battery');
    await dg.press((await dg.evaluate(e => e.localName)) === 'textarea' ? 'Control+Enter' : 'Enter');
    await surface.getByText('7 shapes').waitFor();
    await surface.getByRole('button', {name: /^Done/}).click();
    await expect
      .poll(() => readFileSync(join(copy, 'pedal/diagrams/pedal-1.diagram.svg'), 'utf8'), {message: 'the box saved'})
      .toContain('"text":"Battery"');
    await shot(mine, info, 'copy');
  }
});

test('My Hub: the coffee cards run in Julia, and plot.jl draws its JulixPlot figure', async ({open, launcher}, info) => {
  test.skip(app() !== 'malachite', "Malachite's notes");
  // as malachite.spec's Julia cell: on CI runners the hub's first Julia install ends at once on some runs (malachite#93);
  // there the golden check `plot` (hubs/my-hub/example.toml) runs plot.jl and checks its figure instead
  test.skip(!!process.env.CI, "malachite#93: on CI runners the hub's Julia install exits 0 with no log on some runs");
  test.setTimeout(900_000);
  const page = await openFolder(launcher, await open('malachite'), hub);
  await (await treeFile(page, 'uni/numerics-hw4/hw4.md')).click();
  const card = (file: string) => page.getByRole('group', {name: new RegExp(`^Run card .*${file.replace('.', '\\.')}$`)});
  await card('cooling.jl')
    .getByRole('button', {name: /^(Run|Rerun)/})
    .first()
    .click(); // Rerun: a run of an older text, kept
  await expect(card('cooling.jl').getByText(/Drinkable after 11\.0 min/)).toBeVisible({timeout: 600_000});
  await card('plot.jl')
    .getByRole('button', {name: /^(Run|Rerun)/})
    .first()
    .click(); // Rerun: a run of an older text, kept
  await expect(card('plot.jl').getByText(/cached ·/)).toBeVisible({timeout: 600_000});
  const figures = () =>
    card('plot.jl').evaluate(n => [...n.querySelectorAll('svg, canvas, img')].filter(e => e.getBoundingClientRect().width > 200).length);
  await expect.poll(figures, {message: 'a figure in the card'}).toBeGreaterThan(0);
  await card('plot.jl').scrollIntoViewIfNeeded();
  await shot(page, info);
});

test('My Hub: a note embeds its flow and a part of it; a CSV, a model and a note section embed too', async ({open, launcher}, info) => {
  test.skip(app() !== 'malachite', "Malachite's notes");
  const page = await openFolder(launcher, await open('malachite'), hub);
  knownBug('malachite#103, malachite#104', 'flow, CSV, Modelica and note embeds (malachite#105, #106) are newer than this Malachite', {
    malachite: '0.1.0-beta.20',
  });
  // tutorial step 2: balcony.md embeds watering.psf, then its frame "Each pot"
  // the whole note at once: Read (Live draws only the lines in view), or the note in one mode (malachite#141)
  const read = async (note: string) => {
    await (await treeFile(page, note)).click();
    await readView(page);
  };
  await read('balcony/balcony.md');
  const flow = page.getByRole('group', {name: /^Flow .*watering\.psf$/});
  await expect(flow).toBeVisible({timeout: 30_000});
  await expect(flow.getByLabel('hello: say')).toBeVisible();
  const part = page.getByRole('group', {name: /^Flow .*watering\.psf#Each pot$/});
  await part.scrollIntoViewIfNeeded();
  await expect(part).toContainText('Each pot');
  await expect(part.getByLabel('pour: wait')).toBeVisible();
  await expect(part.getByLabel('hello: say')).toHaveCount(0); // outside the frame: a stub, not a block
  await shot(page, info, 'flow');
  // the model's card, the CSV's plot, a note's section
  await read('pedal/pedal.md');
  await expect(page.getByText('Open in Articula').or(page.getByText('Copy to Articula')).first()).toBeVisible({timeout: 30_000});
  await read('journal/2026-11-28.md');
  await expect(page.getByText('Pearson', {exact: false}).first()).toBeVisible({timeout: 30_000});
  await read('uni/stats-hw2/hw2.md');
  const plot = page.locator('.file-slot svg, .file-slot canvas, .pm-embed .csvplot svg, .pm-embed .csvplot canvas').first();
  await expect(plot).toBeVisible({timeout: 30_000});
  await plot.scrollIntoViewIfNeeded();
  await shot(page, info);
});
