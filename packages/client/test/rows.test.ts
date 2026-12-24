// What a search gets of Paperboat's lists (src/rows.ts): each thing once, and nothing but short text. That the search
// finds it: apps/launcher/test/manifestRows.test.ts.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {manifestRows} from '../src/rows.ts';
import type {App, Runtime} from '../src/types.ts';
import type {IndexPackage} from '../src/packages.ts';

const app = (name: string, more: Partial<App> = {}): App => ({
  name,
  label: name,
  description: '',
  installed: null,
  sessions: 0,
  runtimes: [],
  repo: '',
  ...more,
});
const pkg = (name: string, addons: IndexPackage['addons'], more: Partial<IndexPackage> = {}): IndexPackage => ({
  name,
  version: '1.0.0',
  description: '',
  index: 'lab',
  paid: false,
  shadowed: false,
  addons,
  ...more,
});
const runtime = (name: string, more: Partial<Runtime> = {}) => ({name, version: '1', modes: [], backends: {}, ...more}) as Runtime;
const ids = (of: Parameters<typeof manifestRows>[0]) => manifestRows(of).map(r => r.id);

test('an app and what it can do; where it is not in the search, or has no release yet, no row', () => {
  const act = {run: 'page' as const, label: 'Do'};
  const rows = manifestRows({
    apps: [
      app('solid', {
        label: 'Solid',
        installed: {version: '1.0.0', from: ''},
        alias: ['cad'],
        actions: [
          {...act, id: 'pad', name: 'solid.pad', on: ['face'], description: 'Pads it.', alias: ['pull']},
          {...act, id: 'check', name: 'solid.check', types: ['mo', '@hub']},
          {...act, id: 'open', name: 'solid.open', types: ['@station'], where: ['search']},
          {...act, id: 'card', name: 'solid.card', types: ['mo'], where: ['card']},
        ],
      }),
      app('later', {available: false}),
      app('old'), // of a Paperboat that says no words
    ],
  });
  assert.deepEqual(rows, [
    {id: 'app:solid', kind: 'app', installed: true, label: 'Solid', description: '', alias: ['cad']},
    {id: 'solid.pad', kind: 'action', on: ['face'], installed: true, label: 'Do', description: 'Pads it.', alias: ['pull']},
    {id: 'solid.check', kind: 'action', on: ['file.mo'], installed: true, label: 'Do', description: '', alias: []},
    {id: 'solid.open', kind: 'action', installed: true, label: 'Do', description: '', alias: []},
    {id: 'app:old', kind: 'app', installed: false, label: 'old', description: '', alias: []},
  ]);
});

test('a package is listed once: not beside the app or runtime it holds, and with its only thing as one row', () => {
  const thing = (kind: string, name: string, more = {}) => ({kind, name, provides: [], ...more});
  assert.deepEqual(
    ids({
      apps: [app('demo')],
      runtimes: [runtime('julia'), runtime('julia')],
      packages: [
        pkg('demo', [thing('app', 'demo'), thing('example', 'hello')]),
        pkg('julia-rt', [thing('runtime', 'julia')]),
        pkg('kit', [thing('toolkit', 'arm'), thing('toolkit', 'leg')]),
        pkg('kit', [thing('toolkit', 'arm')], {shadowed: true}),
      ],
      installed: [{name: 'kit'}, {name: 'demo', addons: [thing('app', 'demo')]}, {name: 'mine', addons: [thing('toolkit', 'mine')]}],
    }),
    [
      'app:demo',
      'runtime:julia',
      'package:demo/example:hello',
      'package:kit',
      'package:kit/toolkit:arm',
      'package:kit/toolkit:leg',
      'package:mine',
    ],
  );
  const [one] = manifestRows({
    packages: [
      pkg('filters', [thing('toolkit', 'kalman', {description: 'The best estimate.', alias: ['sensor fusion']})], {alias: ['tracking']}),
    ],
    installed: [{name: 'filters'}],
  });
  assert.deepEqual(one, {
    id: 'package:filters',
    kind: 'package',
    installed: true,
    label: 'filters',
    description: 'The best estimate.',
    alias: ['tracking', 'sensor fusion'],
  });
});

test('what a manifest says is cut to a row, and text that would show as another is left out', () => {
  const [row] = manifestRows({
    runtimes: [
      runtime('rust', {
        label: 'Rust\u202e',
        description: '\u{1f980}'.repeat(81),
        alias: ['rs', 'two\nlines', 'x'.repeat(25), ' ', ...'abcdefgh'],
      }),
    ],
  });
  assert.equal(row.label, 'rust');
  assert.equal(row.description, `${'\u{1f980}'.repeat(79)}…`);
  assert.deepEqual(row.alias, ['rs', ...'abcdefg']);
});
