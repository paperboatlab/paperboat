// Articula: Check a model, then Export station makes a .pst.
import {cpSync, existsSync, mkdirSync, rmSync} from 'node:fs';
import {join} from 'node:path';
import {examples, expect, openFolder, root, shot, test} from './lib.ts';

test('a model: Check says it is balanced, and Export station makes a .pst', async ({open, launcher}, info) => {
  test.setTimeout(600_000);
  const dir = join(root, 'work', 'decay'), pst = join(dir, 'stations/decay.pst');  // where the export dialog puts it
  rmSync(dir, {recursive: true, force: true});
  mkdirSync(dir, {recursive: true});
  cpSync(join(examples, 'modelica/01-decay/Decay.mo'), join(dir, 'Decay.mo'));
  const page = await openFolder(launcher, await open('articula'), dir);
  // a double click opens it, once the class list has loaded behind the row
  await expect(async () => {
    await page.getByRole('treeitem').filter({hasText: 'Decay'}).first().dblclick();
    await expect(page.getByText('No model open')).toHaveCount(0, {timeout: 3_000});
  }).toPass({timeout: 120_000});

  await page.getByRole('button', {name: 'Check', exact: true}).click();
  await expect(page.getByLabel('Equation and unknown balance')).toContainText('1 / 1', {timeout: 300_000});  // the balance itself (the old card's or the run notch's), not its live region
  await expect(page.getByText('0 errors · 0 warnings')).toBeVisible();
  await shot(page, info, 'check');

  // Model › Export as › Station…: the dialog on Station (the station's keys moved into the run notch, articula#100)
  await page.keyboard.press('Escape');  // the Console window the Check opened
  await page.getByRole('menubar').getByRole('menuitem', {name: 'Model', exact: true}).click();
  await page.getByRole('menuitem', {name: /^Export as/}).hover();
  await page.getByRole('menuitem', {name: /^Station…/}).click();
  const ask = page.getByRole('dialog');
  await expect(ask).toContainText('Station');
  await shot(page, info, 'export');
  await ask.getByRole('button', {name: /^Export/}).last().click();
  await expect.poll(() => existsSync(pst), {timeout: 300_000, message: `no ${pst}`}).toBe(true);
  await shot(page, info);
});
