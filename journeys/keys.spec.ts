// Julix, Malachite, Articula: Settings › Editor › Keys › Vim, then the mode line is one row under the code, `O`
// inserts and `:w` saves; Edit › Editor keys switches too.
import {mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import type {Page} from '@playwright/test';
import {expect, heardSaved, noteSource, openFolder, root, shot, test, type App} from './lib.ts';

// longer than the window: a mode line that floats over the code has code under it
const more = Array.from({length: 60}, (_, i) => `y${i} = ${i}`);
/** A file of the user's, and how its code editor is reached. */
const FILE: Partial<Record<App, {name: string; text: string; note: string; edit: (page: Page) => Promise<unknown>}>> = {
  julix: {name: 'a.jl', note: '# Q', text: `x = 1\n${more.join('\n')}\n`, edit: p => p.getByRole('treeitem', {name: 'a.jl'}).click()},
  // a note's Markdown is its source (Ctrl K › Edit source)
  malachite: {
    name: 'note.md',
    note: 'Q',
    text: `# A note\n\nx = 1\n\n${more.join('\n\n')}\n`,
    edit: async p => {
      await p.getByRole('treeitem', {name: /note\.md/}).click();
      await noteSource(p);
    },
  },
  articula: {
    name: 'A.mo',
    note: '// Q',
    text: `model A\n  Real x;\n${more.map(l => `  Real ${l.split(' ')[0]};`).join('\n')}\nequation\n  x = 1;\n${more.map(l => `  ${l};`).join('\n')}\nend A;\n`,
    edit: async p => {
      await expect(async () => {
        // a double click opens it, once the class list has loaded behind the row
        await p.getByRole('treeitem').filter({hasText: 'A'}).first().dblclick();
        await expect(p.getByText('No model open')).toHaveCount(0, {timeout: 3_000});
      }).toPass({timeout: 120_000});
      await p.getByRole('menubar').getByRole('menuitem', {name: 'View', exact: true}).click();
      await p.getByRole('menuitemcheckbox', {name: 'Text', exact: true}).click();
      // articula#68: on a fresh install the Modelica library can't install and the Console covers the editor; hide it
      // as a user would (View › Console), so the editor's keys are what this checks
      await p.getByRole('menubar').getByRole('menuitem', {name: 'View', exact: true}).click();
      const shown = p.getByRole('menuitemcheckbox', {name: /^Console/});
      if ((await shown.getAttribute('aria-checked')) === 'true') await shown.click();
      else await p.keyboard.press('Escape');
    },
  },
};

test('Vim from Settings: one mode row under the code, insert mode, :w saves; Edit › Editor keys switches', async ({
  open,
  launcher,
}, info) => {
  const app = info.project.metadata.app as App,
    {name, text, note, edit} = FILE[app]!;
  const dir = join(root, 'work', `keys-${app}`),
    file = join(dir, name);
  rmSync(dir, {recursive: true, force: true}); // a new folder: no hub or editor settings of an earlier run
  mkdirSync(dir, {recursive: true});
  writeFileSync(file, text);
  const page = await openFolder(launcher, await open(app), dir);
  await edit(page);
  const code = page
    .locator('.cm-editor')
    .filter({has: page.locator('.cm-content[contenteditable="true"]')})
    .first();
  await code.waitFor();

  await page.keyboard.press('Control+Comma');
  const settings = page.getByRole('dialog', {name: 'Settings'});
  await settings.getByRole('navigation').getByRole('button', {name: 'Editor'}).click();
  const keys = settings.getByRole('button', {name: 'Keys', exact: true});
  await expect(keys).toHaveText('Standard');
  await keys.click();
  await page.getByRole('menuitemcheckbox', {name: /^Vim/}).click();
  await expect(keys).toHaveText('Vim');
  await page.keyboard.press('Escape');
  await expect(settings).toHaveCount(0);

  const mode = code.locator('.cm-vim-panel').last(); // the editor's own, after any cell's inside it
  await expect(mode).toContainText('NORMAL');
  await shot(page, info, 'vim');

  await code.locator('.cm-line').first().click();
  // a line of its own above the second, a comment in the file's language: the file stays one the app saves
  await page.keyboard.type('jO');
  await expect(mode).toContainText('INSERT');
  await page.keyboard.type(note);
  await page.keyboard.press('Escape');
  await page.keyboard.type(':w');
  await page.keyboard.press('Enter');
  await expect.poll(() => readFileSync(file, 'utf8'), {message: ':w saved the insert'}).toContain(note);
  await heardSaved(page); // the window closes as the test ends
  expect(
    readFileSync(file, 'utf8')
      .split('\n')
      .filter(l => !l.includes(note))
      .join('\n'),
  ).toBe(text);

  await page.getByRole('menubar').getByRole('menuitem', {name: 'Edit', exact: true}).click();
  await expect(page.getByRole('menuitemcheckbox', {name: 'Editor keys: Vim'})).toHaveAttribute('aria-checked', 'true');
  await page.getByRole('menuitemcheckbox', {name: 'Editor keys: Standard'}).click();
  await expect(mode).toHaveCount(0);
  await page.getByRole('menubar').getByRole('menuitem', {name: 'Edit', exact: true}).click();
  await page.getByRole('menuitemcheckbox', {name: 'Editor keys: Vim'}).click();
  await expect(mode).toContainText('NORMAL');

  // last, so the rest above still runs: the mode line is one slim row
  await code.locator('.cm-scroller').evaluate(e => ((e.scrollTop = 0), window.scrollTo(0, 0)));
  await shot(page, info);
  const box = (await mode.boundingBox())!,
    editor = (await code.boundingBox())!;
  expect(box.height, 'one row').toBeLessThanOrEqual(22);
  // under the code, inside its editor, over none of the code one can see
  const covered = await code.evaluate((ed, row) => {
    const view = ed.querySelector('.cm-scroller')!.getBoundingClientRect();
    const top = Math.max(view.top, 0),
      bottom = Math.min(view.bottom, innerHeight); // what one can see of the code
    return [...ed.querySelectorAll('.cm-line')]
      .map(l => l.getBoundingClientRect())
      .map(r => ({top: Math.max(r.top, top), bottom: Math.min(r.bottom, bottom)}))
      .filter(r => r.top < r.bottom && r.top < row.y + row.height - 1 && r.bottom > row.y + 1).length;
  }, box);
  expect(covered, 'lines of code under the mode line').toBe(0);
  expect(box.y + box.height, 'inside the editor').toBeLessThanOrEqual(editor.y + editor.height + 1);
});
