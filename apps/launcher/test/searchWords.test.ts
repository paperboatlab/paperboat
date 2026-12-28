// Ctrl K's rows and the words they are found by (src/searchItems.ts, src/searchWords.ts): what somebody new may type for
// 25 things to do (thought up, not from a study), and the row each must find among the first three, 85 times of 100. A
// word nobody finds goes in here together with its fix. The window itself: e2e/launcher.spec.ts.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {test} from 'node:test';
import {parse} from 'smol-toml';
import {indexRows, searchRows, settingItems} from '@paperboatlab/ui';
import type {Command} from '@paperboat/client/browser';
import {FIRST_STEPS, searchItems, type SearchDoes} from '../src/searchItems.ts';
import {CHANNEL_SETTING, COMMAND_WORDS, OWN_WORDS} from '../src/searchWords.ts';

const toml = fs.readFileSync(path.join(import.meta.dirname, '../../../src/cli/commands.toml'), 'utf8');
const commands = (parse(toml) as unknown as {command: Partial<Command>[]}).command.map(
  c => ({args: '', app: '', alias: [], tui: false, ...c}) as Command,
);
const pages = ['Apps', 'Stations', 'Packages', 'Runtimes', 'Console'].map(label => ({id: label.toLowerCase(), label}));
const did: string[] = [];
const does: SearchDoes = {
  page: id => did.push(`page ${id}`),
  hubs: () => did.push('hubs'),
  settings: () => did.push('settings'),
  docs: () => did.push('docs'),
  about: () => did.push('about'),
  run: c => did.push(`run ${c.name}`),
  fill: c => did.push(`fill ${c.name}`),
};
const rows = searchItems(pages, commands, [], does);
const settings = settingItems(['general', 'launcher'].map(id => ({id, label: id})), () => {}, [CHANNEL_SETTING]);
// the manuals' pages come after all of them, whatever is typed
const index = indexRows([...rows, ...settings].map(r => ({...r, name: r.label, can: true})));
const found = (q: string) => searchRows(index, q).map(f => f.row.name);

const TYPED: [want: string, ...typed: string[]][] = [
  ['Go to Apps', 'apps', 'open simplicial', 'start app', 'programs', 'launch'],
  ['app install', 'install app', 'download app', 'get app', 'instal app'],
  ['app update', 'update app', 'upgrade app', 'new version of app'],
  ['app uninstall', 'uninstall', 'remove app', 'delete app'],
  ['example list', 'examples', 'samples', 'demo', 'tutorials'],
  ['Go to Packages', 'packages', 'libraries', 'toolkits', 'plugins', 'extensions'],
  ['package add', 'pkg', 'pkg add', 'julia package', 'add package', 'pip install', 'python package'],
  ['package install', 'install package', 'get package', 'pkg install'],
  ['package remove', 'remove package', 'uninstall package', 'delete package'],
  ['package search', 'find package', 'search packages', 'browse packages'],
  ['package doctor', 'repair', 'fix packages', 'broken package'],
  ['Go to Runtimes', 'runtimes', 'kernels', 'julia', 'python'],
  ['runtime stats', 'memory', 'cpu', 'ram usage', 'slow'],
  ['runtime interrupt', 'stop kernel', 'ctrl c', 'stuck', 'cancel'],
  ['runtime prune', 'free space', 'clean up', 'disk space'],
  ['session stop', 'stop session', 'kill', 'stop all', 'quit app'],
  ['Hubs (connect or manage)', 'open hub', 'hubs', 'shared hub', 'projects', 'connect'],
  ['hub new', 'new hub', 'create hub', 'new project'],
  ['hub history', 'versions', 'backup', 'what changed'],
  ['pbr export', 'csv', 'export csv', 'excel', 'save as csv'],
  ['update', 'check for updates', 'new version', 'upgrade', 'latest version'],
  ['channel', 'beta', 'nightly', 'channel'],
  ['share', 'share', 'invite', 'collaborate', 'share hub'],
  ['Settings', 'settings', 'preferences', 'dark mode', 'theme', 'font size', 'shortcuts'],
  ['Documentation', 'docs', 'help', 'manual', 'guide', 'how to'],
];

test('what somebody new types finds its row among the first three, 85 times of 100', () => {
  const missed = TYPED.flatMap(([want, ...typed]) => {
    assert.ok(
      rows.some(r => r.label === want),
      `no row is called ${want}`,
    );
    return typed.filter(q => !found(q).slice(0, 3).includes(want)).map(q => `${q} (${want}: ${found(q).slice(0, 3)})`);
  });
  const all = TYPED.reduce((n, [, ...typed]) => n + typed.length, 0);
  if (process.env.WORDS) console.log(`${all - missed.length} of ${all}`, missed);
  assert.ok(missed.length <= all * 0.15, `${missed.length} of ${all} not found: ${missed.join('; ')}`);
});

test("a shared hub's page in a browser has its hub and no other", () => {
  const hub = searchItems(pages, commands, [], does, true).find(r => r.id === 'go:hubs')!;
  assert.equal(hub.label, 'Hub');
  assert.equal(hub.description, OWN_WORDS['go:hub'].description);
  assert.ok(!rows.some(r => r.label === 'Hub'));
});

test("a name typed whole is the first row, and a page's name its page", () => {
  // Settings, the window, comes before `settings`, the command that prints them
  for (const r of rows) assert.equal(found(r.label)[0].toLowerCase(), r.label.toLowerCase());
  assert.equal(found('settings')[0], 'Settings');
  for (const p of pages) assert.equal(found(p.label.toLowerCase())[0], `Go to ${p.label}`);
});

test('every row says what it does in one sentence and has other words', () => {
  for (const c of commands) if (!c.tui) assert.ok(COMMAND_WORDS[c.id], `${c.id} has no words in src/searchWords.ts`);
  const ids = new Set(commands.map(c => c.id));
  assert.deepEqual(
    Object.keys(COMMAND_WORDS).filter(id => !ids.has(id)),
    [],
    'words for a command that is gone',
  );
  for (const [id, {alias}] of Object.entries({...OWN_WORDS, ...COMMAND_WORDS}))
    assert.ok(alias.length >= 4 && alias.length <= 8 && alias.every(a => a.length <= 24), id);
  for (const r of rows) assert.ok(r.description && r.description.length <= 80, `${r.id}: ${r.description?.length} letters`);
});

test('a command with something to fill in goes to the Console, the others run; the first steps are rows', () => {
  const pick = (id: string) => rows.find(r => r.id === id)!;
  pick('app.open').run();
  pick('app.list').run();
  pick('file.settings').run();
  assert.deepEqual(did, ['fill app open', 'run app list', 'settings']);
  assert.equal(pick('app.open').action, 'fill in');
  assert.ok(!rows.some(r => r.id === 'paperboat.quit'), "the terminal's own commands are not in the window");
  for (const id of FIRST_STEPS) assert.ok(pick(id), id);
});
