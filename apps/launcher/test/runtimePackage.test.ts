import assert from 'node:assert/strict';
import {test} from 'node:test';
import {expectEvent, noteEvent, runtimePackage} from '../src/notes.ts';

test("a runtime's package, added or refused from its Packages tab: one toast, with its version or why", () => {
  const shown: Record<string, unknown>[] = [];
  const show = (t: object) => (shown.push(t as Record<string, unknown>), 1);
  const added = [{kind: 'julia-package', name: 'DataFrames', version: '1.10.0', owners: ['you']}];
  expectEvent(7, runtimePackage('add', 'Adding DataFrames'));
  noteEvent({event: 'packages.changed', kinds: ['julia-package'], added, removed: [], packages: [], from: 'launcher'} as never, show);
  expectEvent(8, runtimePackage('remove', 'Removing DataFrames'));
  noteEvent(
    {event: 'packages.changed', kinds: ['julia-package'], added: [], removed: added, packages: [], from: 'launcher'} as never,
    show,
  );
  expectEvent(9, runtimePackage('add', 'Adding Nope'));
  noteEvent({event: 'packages.failed', package: 'Nope', why: 'no package Nope', command: 'package add', from: 'launcher'} as never, show);
  assert.deepEqual(
    shown.map(t => [t.id, t.title, t.detail]),
    [
      [7, 'DataFrames added', '1.10.0'],
      [8, 'DataFrames removed', '1.10.0'],
      [9, 'Adding Nope: failed', shown[2].detail],
    ],
  );
  assert.match(String(shown[2].detail), /no package Nope/);
  assert.equal((shown[2].actions as {label: string}[])[0].label, 'Details');
});
