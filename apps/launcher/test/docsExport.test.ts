// The Launcher's docs export and help ids (paperboat-ui docs/export.md): every id the window uses is exported and every
// exported id is used; its toasts take their words from the catalogue (src/messages.ts), never inline;
// docs/export/launcher/ is as the code makes it, and --check fails when it isn't. F1 itself, in the window:
// e2e/launcher.spec.ts (help: F1 in the rail, a page or a dialog).
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {test} from 'node:test';
import {MESSAGES, say} from '../src/messages.ts';

const root = path.join(import.meta.dirname, '..');
const out = path.join(root, '../../docs/export/launcher');
const src = fs.readdirSync(path.join(root, 'src')).filter(f => /\.tsx?$/.test(f))
  .map(f => ({file: `src/${f}`, text: fs.readFileSync(path.join(root, 'src', f), 'utf8')}));
const text = (file: string) => src.find(f => f.file === file)!.text;
/** INTERFACE's ids, read from src/docs.ts (it imports the kit, which node doesn't load as it is). */
const iface = [...text('src/docs.ts').matchAll(/\{id: '(launcher\.(?:panel|page|dialog)\.[a-z0-9-]+)', kind: '(\w+)'/g)]
  .map(m => ({id: m[1], kind: m[2]}));
/** The pages the rail shows (src/keys.ts), by the name App.tsx gives HELP[page]. */
const pages = [...text('src/keys.ts').match(/ALL_PAGES = \[([^\]]+)\]/)![1].matchAll(/'(\w+)'/g)].map(m => m[1].toLowerCase());
const exportCheck = () => spawnSync(process.execPath, [path.join(root, 'scripts/docs-export.ts'), '--check'], {cwd: root, encoding: 'utf8'});

test('every rail, page and dialog id is used by the window, and every one it uses is exported', () => {
  assert.ok(iface.length >= 20, 'INTERFACE read from src/docs.ts');
  const used = new Set<string>();
  for (const {file, text} of src) {
    if (file === 'src/docs.ts') continue;
    for (const m of text.matchAll(/HELP(?:\.([a-z]+)|\[['"]([a-z-]+)['"]\])/g)) used.add(m[1] ?? m[2]);
    // a page's id is HELP[page], the page the rail shows
    if (/data-help=\{HELP\[page\]\}/.test(text)) for (const p of pages) used.add(p);
    assert.doesNotMatch(text, /['"]launcher\.(panel|page|dialog)\./, `${file} types an id out: use HELP`);
  }
  const names = new Set(iface.map(e => e.id.split('.')[2]));
  assert.deepEqual([...used].filter(n => !names.has(n)), [], 'used, not in INTERFACE');
  assert.deepEqual([...names].filter(n => !used.has(n)), [], 'in INTERFACE, used nowhere');
  assert.deepEqual(iface.filter(e => e.kind === 'page').map(e => e.id.split('.')[2]), pages, 'a page for each the rail shows, in its order');
});

test('every message id the window says is in the catalogue, and every one in it is said', () => {
  const ids = new Set<string>(MESSAGES.map(m => m.id));
  const used = new Set<string>();
  for (const {file, text} of src) {
    if (file === 'src/messages.ts') continue;
    for (const m of text.matchAll(/['"](launcher\.msg\.[a-z0-9-]+)['"]/g)) {
      assert.ok(ids.has(m[1]), `${file}: ${m[1]} isn't in src/messages.ts`);
      used.add(m[1]);
    }
  }
  assert.deepEqual([...ids].filter(id => !used.has(id)), [], 'in the catalogue, said nowhere');
});

test('the catalogue: ids of the form, said once, meaning and fix, every {value} declared and used', () => {
  const seen = new Set<string>();
  for (const m of MESSAGES) {
    assert.match(m.id, /^launcher\.msg\.[a-z0-9]+(-[a-z0-9]+)*$/);
    assert.ok(!seen.has(m.id), `${m.id} twice`); seen.add(m.id);
    assert.equal(m.from, 'page', `${m.id}: the Launcher's own words are its window's`);
    assert.ok(m.meaning.length > 10 && m.fix.length > 5, `${m.id}: meaning and fix`);
    const holes = new Set([...`${m.title} ${'detail' in m ? m.detail : ''}`.matchAll(/\{(\w+)\}/g)].map(x => x[1]));
    const params = new Set(Object.keys(('params' in m ? m.params : undefined) ?? {}));
    assert.deepEqual([...holes].sort(), [...params].sort(), `${m.id}: its {values} and params`);
  }
  assert.deepEqual(say('launcher.msg.app-not-started', {app: 'Julix', error: 'no port'}),
    {id: 'launcher.msg.app-not-started', title: 'Julix did not start', detail: 'no port'});
  // a value given as null leaves out its detail
  assert.equal(say('launcher.msg.update-installed', {version: '0.9.0', restart: null}).detail, undefined);
});

test('no toast with its own words: each is toast(id, values), news(said) or the kit\'s kitToast', () => {
  // a show(…) spreads its words first, after the id it replaces: toast(…), kitToast(…), news(…), or a package's
  // word(…), which says them so (Packages.tsx)
  const words = /^show\((?:toast\(|\{(?:id(?::[^,]+)?,\s*)?\.\.\.(?:toast|kitToast|news|word|wait\.word)\()/;
  let n = 0;
  for (const {file, text} of src) {
    for (const m of text.matchAll(/\bshow\(/g)) {
      const at = text.slice(m.index);
      if (/^show\((id|n)\)|^show\(\)/.test(at)) continue;
      n++;
      assert.match(at.slice(0, 120), words, `${file}: a toast with its own words`);
    }
  }
  assert.ok(n > 30, 'the toasts found');
});

test('docs/export/launcher is as the code makes it, and holds every id', () => {
  const r = exportCheck();
  assert.equal(r.status, 0, r.stderr + r.stdout);
  const help = JSON.parse(fs.readFileSync(path.join(out, 'help-ids.json'), 'utf8'));
  assert.equal(help.schema, 'paperboat-help-ids/1');
  assert.equal(help.app, 'launcher');
  const ids = help.ids.map((e: {id: string}) => e.id);
  assert.deepEqual(ids.slice(0, iface.length), iface.map(e => e.id), 'the interface first, in window order');
  for (const m of MESSAGES) assert.ok(ids.includes(m.id), m.id);
  for (const k of ['kit.msg.package-made', 'kit.msg.copied']) assert.ok(ids.includes(k), k);
  const keys = JSON.parse(fs.readFileSync(path.join(out, 'keys.json'), 'utf8')).keys as {keys: string; does?: string}[];
  assert.match(keys.find(k => k.keys === 'F1')?.does ?? '', /On a page or dialog: its page in the Interface reference/);
  assert.ok(keys.some(k => k.keys === 'Alt 1'), 'the pages\' keys');
  // the settings the Launcher shows: General and its own; no Editor page (no code editor)
  const settings = JSON.parse(fs.readFileSync(path.join(out, 'settings.json'), 'utf8')).settings as {page: string}[];
  assert.deepEqual([...new Set(settings.map(s => s.page))], ['General', 'Launcher']);
  const messages = JSON.parse(fs.readFileSync(path.join(out, 'messages.json'), 'utf8')).messages as {id: string; from: string}[];
  assert.ok(messages.some(m => m.id.startsWith('launcher.msg.')) && messages.some(m => m.from === 'kit'));
  // nothing left where the Launcher's export was before docs/export/launcher (the docs build reads the repository's)
  assert.ok(!fs.existsSync(path.join(root, 'docs/export')), 'apps/launcher/docs/export');
});

test('--check fails on a stale file, a missing one or one left over, and writes nothing', () => {
  const file = path.join(out, 'messages.json'), extra = path.join(out, 'stale.json');
  const was = fs.readFileSync(file, 'utf8');
  try {
    fs.writeFileSync(file, was.replace('"launcher.msg.', '"launcher.msg.x'));
    assert.notEqual(exportCheck().status, 0, 'a stale file');
    assert.notEqual(fs.readFileSync(file, 'utf8'), was, '--check wrote nothing');
    fs.rmSync(file);
    assert.notEqual(exportCheck().status, 0, 'a missing file');
    fs.writeFileSync(file, was);
    fs.writeFileSync(extra, '{}');
    assert.notEqual(exportCheck().status, 0, 'a file left over');
  } finally {
    fs.writeFileSync(file, was);
    fs.rmSync(extra, {force: true});
  }
  assert.equal(exportCheck().status, 0);
});

test('the build opens the next docs in a checkout, a release its own version\'s', () => {
  const build = fs.readFileSync(path.join(root, 'scripts/build.ts'), 'utf8');
  assert.match(build, /__DOCS__/);
  assert.match(build, /const docs = pre \? 'next' : /);
  assert.match(text('src/docs.ts'), /appDocs\(\{app: APP, version: typeof __DOCS__/);
});
