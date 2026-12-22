// Julix: a folder opens, the first run starts its Julia session, and the first figure renders.
import {cpSync, mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {examples, expect, openFolder, root, shot, test, warm} from './lib.ts';

test('a folder: the first run starts Julia and draws the first figure', async ({open, launcher}, info) => {
  test.setTimeout(900_000);
  // a folder of the user's with JulixPlot in its environment, pinned by the JulixPlot example's Manifest
  const dir = join(root, 'work', 'figure');
  mkdirSync(dir, {recursive: true});
  for (const f of ['Project.toml', 'Manifest.toml']) cpSync(join(examples, 'julix/03-julixplot', f), join(dir, f));
  writeFileSync(
    join(dir, 'plot.jl'),
    'using JulixPlot\nfig = Figure()\nax = Axis(fig[1, 1]; title = "squares")\nlines!(ax, 1:10, (1:10) .^ 2)\ndisplay(fig)\n',
  );
  const page = await openFolder(launcher, await open('julix'), dir);
  await page.getByRole('treeitem', {name: 'plot.jl'}).click();
  await page.locator('.cm-content').first().waitFor();
  await shot(page, info, 'opened');

  // timed from the run to its figure, the Julia session's start included
  const t0 = Date.now();
  await page.keyboard.press('F5');
  const figure = page.getByRole('region', {name: 'Figure'});
  await expect(figure).not.toContainText('No figure yet', {timeout: 600_000});
  await expect(figure.locator('canvas, img, .figure svg').first()).toBeVisible();
  const took = (Date.now() - t0) / 1000;
  info.annotations.push({type: 'first figure', description: `${took.toFixed(1)} s after F5`});
  await shot(page, info);
  // with the package folders of an earlier run (lib.ts deps) the figure is there shortly: seconds on a desktop, up to a
  // minute or two on a CI runner of another CPU (Julia's precompiled code is per CPU). A first install fetches and
  // compiles JulixPlot (minutes), so a cold run only checks it ends
  expect(took, `seconds from the first run to its figure (${warm() ? 'warm' : 'cold: first install'})`).toBeLessThan(warm() ? 120 : 600);
});
