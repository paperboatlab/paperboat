// Malachite: a note's Python and Julia cells run, and a JulixPlot figure renders; a note's table and diagram edit in place.
import {cpSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import type {ElectronApplication, Page} from '@playwright/test';
import {examples, expect, heardSaved, knownBug, openFolder, root, shot, test} from './lib.ts';

const NOTE = `# Cells

\`\`\`python
x = 40 + 2
print(f"python says {x}")
\`\`\`

\`\`\`julia
"julia says $(2.5 * 4)"
\`\`\`

\`\`\`julia
using JulixPlot
fig = Figure()
lines!(Axis(fig[1, 1]; title = "squares"), 1:10, (1:10) .^ 2)
fig
\`\`\`
`;

/** The hub of cells, opened: the note, and JulixPlot in the hub's Julia environment (the JulixPlot example's pins). */
async function cells(launcher: ElectronApplication, open: (app: 'malachite') => Promise<Page>) {
  const hub = join(root, 'work', 'cells');
  mkdirSync(hub, {recursive: true});
  for (const f of ['Project.toml', 'Manifest.toml']) cpSync(join(examples, 'julix/03-julixplot', f), join(hub, f));
  writeFileSync(join(hub, 'cells.md'), NOTE);
  const page = await openFolder(launcher, await open('malachite'), hub);
  await page.getByRole('treeitem', {name: /cells\.md/}).click();
  const note = page.getByRole('textbox', {name: /Markdown|the note/}); // Live's editor, or one mode's note (malachite#141)
  return {page, note, run: (i: number) => note.getByRole('button', {name: 'Run', exact: true}).nth(i)};
}

test('a note: a Python cell runs', async ({open, launcher}, info) => {
  const {page, note, run} = await cells(launcher, open);
  await run(0).click();
  await expect(note.getByText('python says 42', {exact: true})).toBeVisible({timeout: 120_000});
  await shot(page, info);
});

test('a note: a Julia cell runs, and a JulixPlot figure renders', async ({open, launcher}, info) => {
  // only this step, only on a CI runner: the hub's first Julia install there ends at once on some runs (malachite#93)
  test.skip(!!process.env.CI, "malachite#93: on CI runners the hub's Julia install exits 0 with no log on some runs");
  test.setTimeout(900_000);
  const {page, note, run} = await cells(launcher, open);
  await run(1).click(); // the first Julia cell: the hub's Manifest installs first when the package folder lacks it
  await expect(note.getByText('julia says 10.0')).toBeVisible({timeout: 600_000});
  await expect(note.getByRole('button', {name: 'Stop'})).toHaveCount(0);
  await run(2).click(); // a running cell's Run is Stop: count them once all are done
  await expect(note.getByRole('button', {name: 'Stop'})).toHaveCount(0, {timeout: 180_000});
  const figures = () =>
    note.evaluate(n => [...n.querySelectorAll('svg, canvas, img')].filter(e => e.getBoundingClientRect().width > 200).length);
  // the figure comes when the cell is done, and a cold depot precompiles JulixPlot first (minutes, "running · Precompiling
  // JulixPlot…"): the run's own budget, not the 30 s of an assertion (QA of 0.7.0, P6: Malachite 0.6.1, a figure 0 after 33 s)
  await expect.poll(figures, {message: 'a figure in the note', timeout: 300_000}).toBeGreaterThan(0);
  await page.mouse.wheel(0, 400);
  await shot(page, info);
});

const TOOLS = `# Tools

| Step | Valve | Level (cm) |
| ---- | :---: | ---------: |
| Fill | open  |         42 |
| Hold | shut  |          9 |

![The steps](diagrams/tools-1.diagram.svg)
`;
/** The diagram the note shows: a .diagram.svg as Malachite writes it (the picture, its shapes in the metadata). */
const DIAGRAM =
  '<svg xmlns="http://www.w3.org/2000/svg" viewBox="-16 -16 328 76" width="328" height="76">\n<style>\n.s{fill:#ffffff;stroke:#45524d;stroke-width:1.5}\n.label .s{fill:none;stroke:none}\n.w{fill:none;stroke:#5f6d68;stroke-width:1.5}\n.ah{fill:#5f6d68}\ntext{fill:#1c2321;font:13px system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;text-anchor:middle}\n.wl{font-size:12px;fill:#4d5a55}\n@media (prefers-color-scheme: dark){.s{fill:#1e2422;stroke:#a3b1ac}.w{stroke:#8e9c97}.ah{fill:#8e9c97}text{fill:#e4ebe8}.wl{fill:#a3b1ac}}\n</style>\n<metadata id="malachite-diagram">\n{"malachite-diagram":1,"shapes":[\n{"id":"n1","kind":"box","x":0,"y":0,"w":120,"h":44,"text":"Fill"},\n{"id":"n2","kind":"box","x":176,"y":0,"w":120,"h":44,"text":"Hold"}\n],"arrows":[\n{"from":"n1","to":"n2","text":""}\n]}\n</metadata>\n<defs><marker id="ah" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse"><path class="ah" d="M0 1 9 5 0 9z"/></marker></defs>\n<g><path class="w" d="M120 22H176" marker-end="url(#ah)"/></g>\n<g class="box"><rect class="s" x="0" y="0" width="120" height="44" rx="6"/><text y="26.5"><tspan x="60">Fill</tspan></text></g>\n<g class="box"><rect class="s" x="176" y="0" width="120" height="44" rx="6"/><text y="26.5"><tspan x="236">Hold</tspan></text></g>\n</svg>\n';

test('a note: a table cell edits in place, a diagram gets a box; both are kept after a reload', async ({open, launcher}, info) => {
  knownBug('malachite#64, malachite#45', 'the table grid and the quick diagram (malachite#97, #100) are newer than this Malachite', {
    malachite: '0.1.0-beta.17',
  });
  const hub = join(root, 'work', 'tools'),
    note = join(hub, 'tools.md'),
    svg = join(hub, 'diagrams', 'tools-1.diagram.svg');
  mkdirSync(join(hub, 'diagrams'), {recursive: true});
  writeFileSync(note, TOOLS);
  writeFileSync(svg, DIAGRAM);
  const page = await openFolder(launcher, await open('malachite'), hub);
  await page.getByRole('treeitem', {name: /tools\.md/}).click();

  // the table is a grid in the note (Live's, or Blocks' in one mode): a cell typed in, the note still an aligned pipe table
  const grid = page.locator('.cm-table table, .pm-grid table').first();
  await grid.locator('td').first().click();
  await page.keyboard.press('End');
  await page.keyboard.type(' to the line');
  await expect
    .poll(() => readFileSync(note, 'utf8'), {message: 'the cell saved, the table aligned'})
    .toContain('| Fill to the line | open  |         42 |');

  // the diagram: Edit on its picture, a box drawn and typed, Done writes the file
  await page.locator('.dg-fig').getByRole('button', {name: 'Edit'}).click();
  const surface = page.locator('.dg-surf');
  await surface.getByText('2 shapes').waitFor();
  await surface.getByRole('button', {name: /^Box/}).click();
  await surface.locator('.dg-canvas').scrollIntoViewIfNeeded();
  const canvas = (await surface.locator('.dg-canvas').boundingBox())!;
  await page.mouse.click(canvas.x + canvas.width / 2, canvas.y + 40); // empty canvas above the two boxes
  // the box's text: an input up to Malachite 0.5.0, a textarea from 0.5.1, where a plain Enter is a new line (malachite#395)
  const dg = surface.locator('.dg-in');
  await dg.fill('Drain');
  await dg.press((await dg.evaluate(e => e.localName)) === 'textarea' ? 'Control+Enter' : 'Enter');
  await surface.getByText('3 shapes').waitFor();
  await surface.getByRole('button', {name: /^Done/}).click();
  await expect.poll(() => readFileSync(svg, 'utf8'), {message: 'the box saved in the diagram'}).toContain('"text":"Drain"');

  // after a reload: the cell and the box are there
  await heardSaved(page);
  await page.reload();
  await page.getByRole('treeitem', {name: /tools\.md/}).click();
  await expect(page.locator('.cm-table td, .pm-grid td').first()).toHaveText('Fill to the line');
  await page.locator('.dg-fig').getByRole('button', {name: 'Edit'}).click();
  await expect(page.locator('.dg-surf .dg-n', {hasText: 'Drain'})).toBeVisible();
  await shot(page, info);
});
