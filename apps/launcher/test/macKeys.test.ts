// Keys as a Mac shows them (paperboat-ui#241): the kit's describe() writes Ctrl as ⌘ there, so a key label
// the Launcher writes itself goes through it. What may still spell "Ctrl …" is the registry's form the kit shows through
// describe (a command's `shortcut`, a panel's `keys`), and the keys that stay Ctrl on a Mac.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {test} from 'node:test';

const root = path.join(import.meta.dirname, '..');
const DIRS = ['src'];

const ALLOWED: [file: RegExp, line: RegExp, why: string][] = [
  [
    /./,
    /\bshortcut[:=]\s*['"][^'"+]*['"]/,
    "a command's or a Key's shortcut: the kit's menus, search and Settings › Shortcuts describe it",
  ],
  [/./, /\bkeys[:=]\s*['"][^'"+]*['"]/, "a rail item's keys, written with spaces: the kit's rail describes them"],
  [/^src\/docs\.ts$/, /\btitle: '/, "a help id's title: read by the docs export as written"],
];

test("no key label the Launcher writes spells Ctrl itself: each goes through the kit's describe (⌘ on a Mac)", () => {
  const found: string[] = [];
  for (const dir of DIRS) {
    const files = fs
      .readdirSync(path.join(root, dir), {recursive: true, encoding: 'utf8'})
      .filter(f => /\.(ts|tsx|js|jsx)$/.test(f) && !f.endsWith('.d.ts'));
    for (const f of files) {
      const file = `${dir}/${f}`;
      fs.readFileSync(path.join(root, file), 'utf8')
        .split('\n')
        .forEach((line, i) => {
          if (/^\s*(\/\/|\*|\/\*|\{\/\*)/.test(line)) return; // a comment
          const code = line.replace(/\s\/\/\s.*$/, '');
          if (!/\bCtrl[ +`]/.test(code) || /\bdescribe(Keys)?\(/.test(code)) return;
          if (ALLOWED.some(([f, l]) => f.test(file) && l.test(code))) return;
          found.push(`${file}:${i + 1}: ${line.trim()}`);
        });
    }
  }
  assert.deepEqual(found, []);
});

test("Ctrl K and Ctrl , take ⌘ on a Mac, never Control (Control K is the text fields' own), and Ctrl elsewhere", async () => {
  const {chordMatches} = await import('@paperboatlab/ui');
  const {SEARCH_KEY, SETTINGS_KEY} = await import('../src/keys.ts');
  const key = (k: string, mods: {ctrlKey?: boolean; metaKey?: boolean}) => ({
    key: k,
    code: '',
    altKey: false,
    shiftKey: false,
    ctrlKey: false,
    metaKey: false,
    ...mods,
  });
  for (const [chord, k] of [
    [SEARCH_KEY, 'k'],
    [SETTINGS_KEY, ','],
  ] as const) {
    assert.equal(chordMatches(chord, key(k, {metaKey: true}), true), true, `⌘ ${k} on a Mac`);
    assert.equal(chordMatches(chord, key(k, {ctrlKey: true}), true), false, `Control ${k} on a Mac`);
    assert.equal(chordMatches(chord, key(k, {ctrlKey: true}), false), true, `Ctrl ${k} on Linux`);
  }
});
