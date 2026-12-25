// Julix: the figure Board (julix#224). A pendulum is run, θ and Figure 1 are dragged out of the Workspace panel to a
// Board, the figure is split into its plots, θ is pinned, the script runs again with another damping (the pinned θ keeps
// its run, the plots follow the new one), a card is resized and another removed, a figure's card is clicked off (the
// Figure pane next to the script closes), and the Board is saved as a results .pbr.
import {cpSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {createHash} from 'node:crypto';
import type {Locator, Page} from '@playwright/test';
import {atMost, examples, expect, openFolder, root, shot, test, versionOf, warm} from './lib.ts';

// A damped pendulum stepped with RK4: θ(t), and θ against ω in the phase plane, in one figure of two plots. Line 1 is
// the damping, changed between the runs.
const PENDULUM = `c = 0.25   # damping: change it and run again
using JulixPlot
f(x) = [x[2], -9.81 * sin(x[1]) - c * x[2]]
function rk4(x, h)
    k1 = f(x); k2 = f(x + h / 2 * k1); k3 = f(x + h / 2 * k2); k4 = f(x + h * k3)
    x + h / 6 * (k1 + 2k2 + 2k3 + k4)
end
t = 0:0.01:10
xs = [[1.0, 0.0]]
for _ in 2:length(t)
    push!(xs, rk4(xs[end], 0.01))
end
θ = [x[1] for x in xs]
ω = [x[2] for x in xs]
fig = Figure(size = (900, 420))
ax1 = Axis(fig[1, 1]; title = "θ(t)", xlabel = "t [s]")
lines!(ax1, t, θ)
ax2 = Axis(fig[1, 2]; title = "phase θ, ω", xlabel = "θ", ylabel = "ω")
lines!(ax2, θ, ω)
display(fig)
`;

type Point = {x: number; y: number};
const centre = async (l: Locator): Promise<Point> => {
  const b = await l.boundingBox();
  if (!b) throw new Error('not on the page');
  return {x: b.x + b.width / 2, y: b.y + b.height / 2};
};
const sleep = (ms: number) => new Promise(r => setTimeout(r, ms));

const work = (page: Page) => page.locator('.board-layer-work');
const board = (page: Page) => page.locator('.board-layer-board');
const workspace = (page: Page) => work(page).locator('.panel[aria-label="Workspace"]');
/** The cards of the Figures tab: the kit's own from Julix 0.11.1, Julix's `.frow` before. */
const figureCards = (page: Page) => workspace(page).locator('.pb-picture-card-face, .frow');
/** The Board's own cards, by the name in their caption. */
const cardOn = (page: Page, name: string) =>
  board(page).locator('.board-cell', {
    has: page.locator('figcaption b', {hasText: new RegExp(`^${name.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')}$`)}),
  });
const onBoard = (page: Page) => page.locator('.board-switch').evaluate(e => (e as HTMLElement).dataset.board === 'true');
/** A note: a kit toast, or the Board's drop note (julix#253: `.drop-note`, not a toast). */
const toast = (page: Page, text: string) => page.locator('.toast, .drop-note', {hasText: text});
/** A card's own key (its pin, its ⋯, its ×), shown while the pointer is over the card. */
async function key(page: Page, card: string, name: RegExp) {
  await cardOn(page, card).hover();
  return cardOn(page, card).getByRole('button', {name});
}
/** The middle of a cell (col, row) of the Board shown. */
const cell = (page: Page, col: number, row: number): Promise<Point> =>
  board(page)
    .locator('.board-grid')
    .evaluate(
      (e, [c, r]) => {
        const s = getComputedStyle(e),
          b = e.getBoundingClientRect();
        const cols = s.gridTemplateColumns.split(' ').map(parseFloat);
        const gap = parseFloat(s.columnGap) || 0;
        const rowH = parseFloat(s.gridAutoRows) || cols[0];
        return {
          x: b.x + parseFloat(s.paddingLeft) + c * (cols[0] + gap) + cols[0] / 2,
          y: b.y + parseFloat(s.paddingTop) + r * (rowH + gap) + rowH / 2,
        };
      },
      [col, row],
    );
/** The Board's file(s), as Julix keeps them in the folder. */
const boardFiles = (dir: string) => {
  const d = join(dir, '.julix', 'boards');
  return existsSync(d)
    ? readdirSync(d)
        .filter(f => f.endsWith('.toml'))
        .sort()
    : [];
};
/** A card's lines in the Board's TOML: its fields as text, `[[card]]` by `[[card]]`. */
const cards = (dir: string, file: string) =>
  readFileSync(join(dir, '.julix', 'boards', file), 'utf8')
    .split(/^\[\[card\]\]\s*$/m)
    .slice(1);
async function until<T>(what: string, get: () => T | undefined | false, ms = 20_000): Promise<T> {
  const end = Date.now() + ms;
  for (;;) {
    let v: T | undefined | false;
    try {
      v = get();
    } catch {
      v = undefined;
    }
    if (v) return v;
    if (Date.now() > end) throw new Error(`never: ${what}`);
    await sleep(100);
  }
}
const hash = (s: string | Buffer) => createHash('sha256').update(s).digest('hex').slice(0, 12);

/** Picks `from` up and carries the pointer, in small steps, out of the Workspace panel over the work: the Board shows
 *  with the drag still in the hand. */
async function carryOut(page: Page, from: Locator) {
  const a = await centre(from);
  await page.mouse.move(a.x, a.y);
  await page.mouse.down();
  await page.mouse.move(a.x - 8, a.y, {steps: 4});
  const p = await workspace(page).boundingBox();
  if (!p) throw new Error('no Workspace panel');
  await page.mouse.move(p.x - 200, p.y + 200, {steps: 10});
  await expect.poll(() => onBoard(page), {message: 'past the panel, the Board shows'}).toBe(true);
}
async function letGoAt(page: Page, p: Point) {
  await page.mouse.move(p.x, p.y, {steps: 8});
  await page.waitForTimeout(150);
  await page.mouse.up();
  await expect.poll(() => onBoard(page), {message: 'let go: back to the script'}).toBe(false);
}

test('the Board: run the pendulum, drag θ and Figure 1 to a Board, split, pin, run again, resize and remove a card, click a figure off, save as .pbr', async ({
  open,
  launcher,
}, info) => {
  test.setTimeout(1_500_000);
  // Boards came with Julix after 0.4.2 (julix#224); a nightly of before them has no Board key either
  const version = versionOf('julix');
  test.skip(atMost(version, '0.4.2'), `Julix ${version} has no Board (from 0.4.3)`);

  // a folder of the user's with JulixPlot in its environment, pinned by the JulixPlot example's Manifest
  const dir = join(root, 'work', 'pendulum');
  rmSync(dir, {recursive: true, force: true});
  mkdirSync(dir, {recursive: true});
  for (const f of ['Project.toml', 'Manifest.toml']) cpSync(join(examples, 'julix/03-julixplot', f), join(dir, f));
  writeFileSync(join(dir, 'pendulum.jl'), PENDULUM);
  const page = await openFolder(launcher, await open('julix'), dir);
  if (/nightly/.test(version)) test.skip(!(await page.locator('.bar .board-key').count()), `Julix ${version} was built before the Board`);
  await expect(page.locator('.bar .board-key')).toBeVisible();
  // Julix calls its console REPL from 0.10.0
  await expect(page.getByRole('region', {name: /^(Console|REPL)$/})).not.toContainText('Julia is starting', {
    timeout: warm() ? 300_000 : 900_000,
  });

  // run it: the Figure pane appears by itself with Figure 1, θ and ω are in the Variables tab
  await page.getByRole('treeitem', {name: 'pendulum.jl'}).click();
  await page.locator('.cm-content').first().waitFor();
  expect(await boardFiles(dir), 'no Board in a new folder').toEqual([]);
  await page.keyboard.press('F5');
  const figure = page.getByRole('region', {name: 'Figure'});
  await expect(figure).toBeVisible({timeout: 600_000});
  await expect(figure.locator('canvas, img, .figure svg').first()).toBeVisible({timeout: 600_000});
  const theta = workspace(page).locator('.var-row-head', {has: page.locator('.var-row-name b', {hasText: 'θ'})});
  await expect(theta).toBeVisible({timeout: 60_000});
  await shot(page, info, 'run');

  // θ dragged out of the Workspace panel: the Board shows at once, with the cells it will take lit; let go and Julix goes
  // back to the script, with a note
  await carryOut(page, theta);
  await expect(board(page).getByRole('tab', {name: 'New board'})).toBeVisible();
  const first = await cell(page, 0, 0);
  await page.mouse.move(first.x, first.y, {steps: 6});
  await expect(board(page).locator('.board-drop.lit')).toBeVisible();
  await shot(page, info, 'drag-theta');
  await letGoAt(page, await cell(page, 0, 0));
  await expect(toast(page, 'θ added to')).toBeVisible();
  await until('the Board in a file', () => boardFiles(dir).length === 1);
  const file = boardFiles(dir)[0];
  expect((await until('θ in the Board', () => cards(dir, file).length === 1 && cards(dir, file)))[0]).toMatch(
    /kind = "variable"[\s\S]*name = "θ"/,
  );
  await expect(figure, 'the script and the Figure pane as they were').toBeVisible();

  // Figure 1, by its card in the Figures tab
  await workspace(page)
    .getByRole('tab', {name: /Figures/})
    .click();
  const figureCard = figureCards(page).filter({hasText: 'Figure 1'}).first();
  await figureCard.waitFor();
  await carryOut(page, figureCard);
  await letGoAt(page, await cell(page, 2, 0));
  await expect(toast(page, 'Figure 1 added to')).toBeVisible();
  await until('the figure in the Board', () => cards(dir, file).length === 2 && cards(dir, file));
  expect(
    cards(dir, file).filter(c => /kind = "figure"\s+script = "pendulum\.jl"\s+figure = 1/.test(c)),
    'Figure 1 of pendulum.jl, a card of the Board',
  ).toHaveLength(1);

  // the Board key (Alt B) shows the Board used last; the figure's ⋯ splits it into its two plots, Undo and again
  await page.keyboard.press('Alt+B');
  await expect.poll(() => onBoard(page)).toBe(true);
  await cardOn(page, 'θ').waitFor();
  await cardOn(page, 'Figure 1').waitFor();
  await expect(cardOn(page, 'Figure 1').locator('.pb-plot2d')).toHaveCount(2, {timeout: 60_000});
  await shot(page, info, 'board');
  await (await key(page, 'Figure 1', /More on Figure 1/)).click();
  const split = page.getByRole('menuitem', {name: /Split into separate plots/});
  await expect(split).toContainText('2 cards');
  await split.click();
  await cardOn(page, 'θ(t)').waitFor();
  await cardOn(page, 'phase θ, ω').waitFor();
  await expect(cardOn(page, 'θ(t)').locator('figcaption')).toContainText('Figure 1 · 1 of 2');
  await expect(cardOn(page, 'phase θ, ω').locator('figcaption')).toContainText('Figure 1 · 2 of 2');
  await until('two plot cards in the file', () => cards(dir, file).filter(c => /kind = "plot"/.test(c)).length === 2);
  await toast(page, 'Figure 1 split into 2 plots').getByRole('button', {name: 'Undo'}).click();
  await cardOn(page, 'Figure 1').waitFor();
  await expect(cardOn(page, 'θ(t)')).toHaveCount(0);
  await (await key(page, 'Figure 1', /More on Figure 1/)).click();
  await page.getByRole('menuitem', {name: /Split into separate plots/}).click();
  await cardOn(page, 'θ(t)').waitFor();
  await expect(cardOn(page, 'Figure 1')).toHaveCount(0);
  await shot(page, info, 'split');

  // pin θ: it keeps this run, its values copied beside the Board's file
  // θ is a Vector: from 0.5.1 (julix#224) a table of its values by index, never a plot, and its rows are what the pin
  // keeps; Julix 0.5.0 and before drew it as a line, its points what the pin keeps
  const asTable = !atMost(version, '0.5.0');
  const thetaCard = cardOn(page, 'θ');
  const thetaShown = async () =>
    asTable
      ? await thetaCard.locator('table.values-table tbody tr').allInnerTexts()
      : await thetaCard.locator('svg polyline').getAttribute('points');
  await expect(asTable ? thetaCard.locator('table.values-table tbody tr').first() : thetaCard.locator('svg polyline')).toBeVisible({
    timeout: 60_000,
  });
  await expect(
    thetaCard.locator(asTable ? 'svg polyline' : 'table.values-table'),
    asTable ? 'a vector is no line' : 'a line, not a table',
  ).toHaveCount(0);
  const before = {theta: await thetaShown(), plot: hash(await cardOn(page, 'θ(t)').locator('.pb-plot2d').screenshot())};
  expect(before.theta?.length, 'θ shows its values').toBeGreaterThan(1);
  await (await key(page, 'θ', /^Pin θ/)).click();
  await until('θ pinned in the file', () => cards(dir, file).some(c => /name = "θ"/.test(c) && /pinned = /.test(c)));
  await until("θ's copy beside the Board", () => {
    const d = join(dir, '.julix', 'boards', file.replace(/\.toml$/, ''));
    return existsSync(d) && readdirSync(d).some(f => f.endsWith('.json')) && statSync(d).isDirectory();
  });
  await expect(cardOn(page, 'θ').locator('figcaption')).toContainText('pinned');

  // back to the script, a heavier damping on line 1, run again; the Board again
  await page.keyboard.press('Alt+B');
  await expect.poll(() => onBoard(page)).toBe(false);
  await page.locator('.cm-content').first().click();
  await page.keyboard.press('Control+Home');
  await page.keyboard.press('Shift+End');
  await page.keyboard.type('c = 1.5   # damping: change it and run again');
  await page.keyboard.press('F5');
  await workspace(page)
    .getByRole('tab', {name: /Figures/})
    .click();
  await expect(figureCards(page).filter({hasText: 'Figure 1'}), 'the second run plotted too').toHaveCount(2, {timeout: 300_000});
  await page.keyboard.press('Alt+B');
  await expect.poll(() => onBoard(page)).toBe(true);
  // the plots follow the newest run, the pinned θ keeps the one it was pinned in
  await expect
    .poll(async () => hash(await cardOn(page, 'θ(t)').locator('.pb-plot2d').screenshot()), {
      timeout: 60_000,
      message: 'θ(t) follows the new run',
    })
    .not.toBe(before.plot);
  await expect(cardOn(page, 'θ').locator('figcaption')).toContainText('pinned');
  expect(await thetaShown(), 'the pinned θ is the run it was pinned in: the same values').toEqual(before.theta);
  await shot(page, info, 'run-again');

  // resize θ with Arrange (its size, the file has it), and take the phase plot off with its ×; Undo is offered
  await board(page).getByRole('button', {name: 'Arrange'}).click();
  await board(page).getByRole('radiogroup', {name: 'Size of θ'}).getByRole('radio', {name: 'XL', exact: true}).click();
  await until('θ XL in the file', () => cards(dir, file).some(c => /name = "θ"/.test(c) && /size = "XL"/.test(c)));
  await board(page).getByRole('button', {name: 'Done'}).click();
  await (await key(page, 'phase θ, ω', /^Remove /)).click();
  await expect(cardOn(page, 'phase θ, ω')).toHaveCount(0);
  await expect(toast(page, 'removed from')).toBeVisible();
  await until('the phase plot gone from the file', () => cards(dir, file).length === 2 && !cards(dir, file).some(c => /plot = 2/.test(c)));
  await shot(page, info, 'resized-removed');

  // save the Board as a results file (the system's save dialog, answered with a path): the .pbr, a zip of its own
  const pbr = join(root, 'work', 'pendulum-runs.pbr');
  rmSync(pbr, {force: true});
  await launcher.evaluate(({dialog}, p) => {
    dialog.showSaveDialog = (async () => ({canceled: false, filePath: p})) as never;
  }, pbr);
  await board(page).getByRole('button', {name: 'More on this Board'}).click();
  await page.getByRole('menuitem', {name: /Save board as…/}).click();
  await until('the .pbr written', () => existsSync(pbr) && statSync(pbr).size > 0, 60_000);
  const bytes = readFileSync(pbr);
  expect(bytes.subarray(0, 2).toString(), 'a zip').toBe('PK');
  const text = bytes.toString('latin1');
  for (const part of ['manifest.toml', 'pendulum.jl']) expect(text, `${part} in the .pbr`).toContain(part);
  await expect(toast(page, 'saved as')).toBeVisible();

  // back to the script and panels as they were; a figure's card clicked off closes the Figure pane next to the script
  await page.keyboard.press('Alt+B');
  await expect.poll(() => onBoard(page)).toBe(false);
  await expect(figure, 'the second run left its figure shown').toBeVisible();
  const on = workspace(page).locator('.pb-picture-card-face.on, .frow.on');
  await expect(on).toHaveCount(1);
  await on.click();
  await expect(figure, 'the Figure pane closes').toHaveCount(0);
  await expect(on).toHaveCount(0);
  await shot(page, info, 'figure-off');
  await figureCards(page).filter({hasText: 'Figure 1'}).first().click();
  await expect(figure, 'a card opens it again').toBeVisible();
});
