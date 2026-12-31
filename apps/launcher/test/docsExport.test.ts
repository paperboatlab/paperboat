// The Launcher's docs export and help ids (paperboat-ui docs/export.md): every id the window uses is exported and every
// exported id is used; its toasts take their words from the catalogue (src/messages.ts), never inline;
// docs/export/launcher/ is as the code makes it, and --check fails when it isn't. F1 itself, in the window:
// e2e/launcher.spec.ts (help: F1 in the rail, a page or a dialog). And the platform's catalogue, the CLI's words
// (src/cli/messages.toml), exported to docs/export/paperboat/.
import '../../../scripts/own-folders.mts';
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {test} from 'node:test';
import {parse} from 'smol-toml';
import {MESSAGES, say} from '../src/messages.ts';

const root = path.join(import.meta.dirname, '..');
const repo = path.join(root, '../..');
const out = path.join(repo, 'docs/export/launcher'),
  platformOut = path.join(repo, 'docs/export/paperboat');
type Entry = {id: string; level?: string; title: string; params?: Record<string, string>; meaning: string; fix: string};
const platform = (parse(fs.readFileSync(path.join(repo, 'src/cli/messages.toml'), 'utf8')) as {message: Entry[]}).message;
/** What says the platform's messages: the CLI and paperboatd. */
const cli = ['src/cli', 'src/daemon', 'src/lib'].flatMap(dir =>
  fs
    .readdirSync(path.join(repo, dir))
    .filter(f => f.endsWith('.cpp'))
    .map(f => ({file: `${dir}/${f}`, text: fs.readFileSync(path.join(repo, dir, f), 'utf8')})),
);
const src = fs
  .readdirSync(path.join(root, 'src'))
  .filter(f => /\.tsx?$/.test(f))
  .map(f => ({file: `src/${f}`, text: fs.readFileSync(path.join(root, 'src', f), 'utf8')}));
const text = (file: string) => src.find(f => f.file === file)!.text;
/** INTERFACE's ids, read from src/docs.ts (it imports the kit, which node doesn't load as it is). */
const iface = [...text('src/docs.ts').matchAll(/\{id: '(launcher\.(?:panel|page|dialog)\.[a-z0-9-]+)', kind: '(\w+)'/g)].map(m => ({
  id: m[1],
  kind: m[2],
}));
/** The pages the rail shows (src/keys.ts), by the name App.tsx gives HELP[page]. */
const pages = [
  ...text('src/keys.ts')
    .match(/ALL_PAGES = \[([^\]]+)\]/)![1]
    .matchAll(/'(\w+)'/g),
].map(m => m[1].toLowerCase());
const exportCheck = () =>
  spawnSync(process.execPath, [path.join(root, 'scripts/docs-export.ts'), '--check'], {cwd: root, encoding: 'utf8'});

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
  assert.deepEqual(
    [...used].filter(n => !names.has(n)),
    [],
    'used, not in INTERFACE',
  );
  assert.deepEqual(
    [...names].filter(n => !used.has(n)),
    [],
    'in INTERFACE, used nowhere',
  );
  assert.deepEqual(
    iface.filter(e => e.kind === 'page').map(e => e.id.split('.')[2]),
    pages,
    'a page for each the rail shows, in its order',
  );
});

test('every message id the window says is in the catalogue, and every one in it is said', () => {
  const ids = new Set<string>(MESSAGES.map(m => m.id));
  const used = new Set<string>();
  // the main process says some too, on the window (main.ts's say: a results file it couldn't open)
  const main = fs
    .readdirSync(path.join(root, 'electron'))
    .filter(f => f.endsWith('.ts'))
    .map(f => ({file: `electron/${f}`, text: fs.readFileSync(path.join(root, 'electron', f), 'utf8')}));
  for (const {file, text} of [...src, ...main]) {
    if (file === 'src/messages.ts') continue;
    for (const m of text.matchAll(/['"](launcher\.msg\.[a-z0-9-]+)['"]/g)) {
      assert.ok(ids.has(m[1]), `${file}: ${m[1]} isn't in src/messages.ts`);
      used.add(m[1]);
    }
  }
  assert.deepEqual(
    [...ids].filter(id => !used.has(id)),
    [],
    'in the catalogue, said nowhere',
  );
});

test('the catalogue: ids of the form, said once, meaning and fix, every {value} declared and used', () => {
  const seen = new Set<string>();
  for (const m of MESSAGES) {
    assert.match(m.id, /^launcher\.msg\.[a-z0-9]+(-[a-z0-9]+)*$/);
    assert.ok(!seen.has(m.id), `${m.id} twice`);
    seen.add(m.id);
    assert.equal(m.from, 'page', `${m.id}: the Launcher's own words are its window's`);
    assert.ok(m.meaning.length > 10 && m.fix.length > 5, `${m.id}: meaning and fix`);
    const holes = new Set([...`${m.title} ${'detail' in m ? m.detail : ''}`.matchAll(/\{(\w+)\}/g)].map(x => x[1]));
    const params = new Set(Object.keys(('params' in m ? m.params : undefined) ?? {}));
    assert.deepEqual([...holes].sort(), [...params].sort(), `${m.id}: its {values} and params`);
  }
  assert.deepEqual(say('launcher.msg.app-not-started', {app: 'Julix', error: 'no port'}), {
    id: 'launcher.msg.app-not-started',
    title: 'Julix did not start',
    detail: 'no port',
  });
  // a value given as null leaves out its detail
  assert.equal(say('launcher.msg.update-installed', {version: '0.9.0', restart: null}).detail, undefined);
});

test("the platform's catalogue: every id the CLI or paperboatd says is in it and every one in it is said; ids of the form, {values} declared", () => {
  const ids = new Set(platform.map(m => m.id)),
    used = new Set<string>();
  for (const {file, text} of cli)
    for (const m of text.matchAll(/"(paperboat\.msg\.[a-z0-9-]+)"/g)) {
      assert.ok(ids.has(m[1]), `${file}: ${m[1]} isn't in src/cli/messages.toml`);
      used.add(m[1]);
    }
  assert.ok(used.size > 200, 'the ids read from src/cli');
  assert.deepEqual(
    [...ids].filter(id => !used.has(id)),
    [],
    'in the catalogue, said nowhere',
  );
  const seen = new Set<string>();
  for (const m of platform) {
    assert.match(m.id, /^paperboat\.msg\.[a-z0-9]+(-[a-z0-9]+)*$/);
    assert.ok(!seen.has(m.id), `${m.id} twice`);
    seen.add(m.id);
    assert.ok(m.meaning.length > 10 && m.fix.length > 5, `${m.id}: meaning and fix`);
    assert.ok(m.level === undefined || ['error', 'warning', 'info', 'done'].includes(m.level), `${m.id}: its level`);
    const holes = new Set([...m.title.matchAll(/\{(\w+)\}/g)].map(x => x[1]));
    assert.deepEqual([...holes].sort(), Object.keys(m.params ?? {}).sort(), `${m.id}: its {values} and params`);
  }
  // a refusal is said by its id (src/cli/said.hpp): a Failure is made from the catalogue's words, or passes on the
  // words of what it caught (the lib's FetchError: its words are the lib's, a later step)
  const main = cli.find(f => f.file === 'src/cli/main.cpp')!.text;
  const made = [...main.matchAll(/(?:throw|return) Failure\(([^;]*);/g)].map(m => m[1]);
  assert.deepEqual(
    made.filter(m => !/^said::words\(|^e\.what\(\), e\.code(, e\.extra)?\)$/.test(m) && !m.startsWith('e.what(), code == 0')),
    [],
    'a Failure with its own words: say(id, values)',
  );
  assert.doesNotMatch(main, /Failure [a-z]+\("/, 'a Failure with its own words');
  // paperboatd: its own refusals are said::error(id, values), never a runtime_error with its words
  const daemon = cli.find(f => f.file === 'src/daemon/main.cpp')!.text;
  assert.doesNotMatch(daemon, /throw std::runtime_error\(/, 'paperboatd says its refusals by id');
  assert.match(daemon, /no\["msg"\] = e\.id/, 'its reply carries the id');
});

test("a failed command's toast links Learn more to the CLI's message, in the platform's docs", () => {
  const docs = text('src/docs.ts');
  assert.match(docs, /export const PLATFORM = 'paperboat'/);
  assert.match(docs, /helpUrl\(PLATFORM, docsAt\(\).version, msg\)/);
  // every toast that shows a command's error is jobFailed's, which carries it, with Details for an error of several lines
  let n = 0;
  for (const {file, text} of src) {
    for (const m of text.matchAll(/\btoast\([^;]*?\b(job|j)\.error/g)) assert.fail(`${file}: ${m[0].slice(0, 80)}`);
    n += [...text.matchAll(/\.\.\.jobFailed\(/g)].length;
  }
  assert.ok(n > 8, 'the toasts found');
});

test("no toast with its own words: each is toast(id, values), jobFailed(id, job), news(said) or the kit's own", () => {
  // a show(…) spreads its words first, after the id it replaces: toast(…), failed(…), jobFailed(…), news(…), a package's
  // word(…), which says them so (Packages.tsx), or the kit's item (Make a package); on one line or, as the formatter
  // writes a long one, over several
  const words = /^show\((?:toast\(|\{\s*(?:id(?::[^,]+)?,\s*)?\.\.\.(?:(?:toast|failed|jobFailed|news|word|wait\.word)\(|item\b))/;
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
  assert.deepEqual(
    ids.slice(0, iface.length),
    iface.map(e => e.id),
    'the interface first, in window order',
  );
  for (const m of MESSAGES) assert.ok(ids.includes(m.id), m.id);
  for (const k of ['kit.msg.package-made', 'kit.msg.copied']) assert.ok(ids.includes(k), k);
  const keys = JSON.parse(fs.readFileSync(path.join(out, 'keys.json'), 'utf8')).keys as {keys: string; does?: string; menu: string}[];
  // the kit's Screenshot and annotate, once, in the Launcher menu (docsExport adds it, paperboat-ui#281), with no key
  const commands = JSON.parse(fs.readFileSync(path.join(out, 'commands.json'), 'utf8')).commands as {
    id: string;
    menu: string[];
    keys: string[];
  }[];
  assert.deepEqual(
    commands.filter(c => c.id === 'screenshot.annotate').map(c => [c.menu, c.keys]),
    [[['Launcher'], []]],
  );
  assert.match(keys.find(k => k.keys === 'F1')?.does ?? '', /On a page or dialog: its page in the Interface reference/);
  assert.ok(
    keys.some(k => k.keys === 'Alt 1'),
    "the pages' keys",
  );
  // the settings the Launcher shows: General and its own; no Editor page (no code editor)
  const settings = JSON.parse(fs.readFileSync(path.join(out, 'settings.json'), 'utf8')).settings as {page: string}[];
  assert.deepEqual([...new Set(settings.map(s => s.page))], ['General', 'Launcher']);
  const messages = JSON.parse(fs.readFileSync(path.join(out, 'messages.json'), 'utf8')).messages as {
    id: string;
    from: string;
    title: string;
  }[];
  assert.ok(messages.some(m => m.id.startsWith('launcher.msg.')) && messages.some(m => m.from === 'kit'));
  // the docs head each message with its title, so none of the Launcher's is only a value
  assert.deepEqual(
    [...messages, ...help.ids].filter((m: {id: string; title?: string}) => m.id.startsWith('launcher.') && /^\{\w+\}$/.test(m.title ?? '')),
    [],
  );
  // the platform's: the CLI's catalogue, at the platform's version
  const said = JSON.parse(fs.readFileSync(path.join(platformOut, 'messages.json'), 'utf8'));
  assert.deepEqual(
    [said.app, said.version],
    ['paperboat', fs.readFileSync(path.join(repo, 'CMakeLists.txt'), 'utf8').match(/project\(paperboat VERSION ([\d.]+)/)![1]],
  );
  assert.deepEqual(
    said.messages.map((m: {id: string}) => m.id),
    platform.map(m => m.id),
  );
  assert.ok(
    said.messages.every((m: {from: string; level: string}) => m.from === 'server' && ['error', 'warning', 'info'].includes(m.level)),
  );
  // no window, so none of the kit's commands (kitCommands: false)
  assert.deepEqual(JSON.parse(fs.readFileSync(path.join(platformOut, 'keys.json'), 'utf8')).keys, []);
  // nothing left where the Launcher's export was before docs/export/launcher (the docs build reads the repository's)
  assert.ok(!fs.existsSync(path.join(root, 'docs/export')), 'apps/launcher/docs/export');
});

test('--check fails on a stale file, a missing one or one left over, and writes nothing', () => {
  const file = path.join(out, 'messages.json'),
    extra = path.join(out, 'stale.json');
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
  // the platform's folder too
  const pfile = path.join(platformOut, 'messages.json'),
    pwas = fs.readFileSync(pfile, 'utf8');
  try {
    fs.writeFileSync(pfile, pwas.replace('"paperboat.msg.', '"paperboat.msg.x'));
    assert.notEqual(exportCheck().status, 0, "a stale file of the platform's");
  } finally {
    fs.writeFileSync(pfile, pwas);
  }
  assert.equal(exportCheck().status, 0);
});

test("the build opens the next docs in a checkout, a release its own version's", () => {
  const build = fs.readFileSync(path.join(root, 'scripts/page.ts'), 'utf8');
  assert.match(build, /__DOCS__/);
  assert.match(build, /const docs = pre \? 'next' : /);
  assert.match(text('src/docs.ts'), /appDocs\(\{app: APP, version: typeof __DOCS__/);
});
