import assert from 'node:assert/strict';
import {test} from 'node:test';
import {expectEvent, noteEvent, runtimePackage} from '../src/notes.ts';

test("a runtime's package, added or refused from its Packages tab: one toast, with its version or why", () => {
  const shown: Record<string, unknown>[] = [];
  const show = (t: object) => (shown.push(t as Record<string, unknown>), 1);
  const added = [{kind: 'julia-package', name: 'DataFrames', version: '1.10.0', owners: ['you']}];
  expectEvent(7, 'package add julia DataFrames', runtimePackage('add', 'Adding DataFrames'));
  noteEvent({event: 'packages.changed', kinds: ['julia-package'], added, removed: [], packages: [], from: 'launcher'} as never, show);
  expectEvent(8, 'package remove julia DataFrames', runtimePackage('remove', 'Removing DataFrames'));
  noteEvent(
    {event: 'packages.changed', kinds: ['julia-package'], added: [], removed: added, packages: [], from: 'launcher'} as never,
    show,
  );
  expectEvent(9, 'package add julia Nope', runtimePackage('add', 'Adding Nope'));
  const why = "Nope can't be installed; nothing was changed:\n  no package Nope\n  no registry has it";
  noteEvent({event: 'packages.failed', package: 'Nope', why, command: 'package add', from: 'launcher'} as never, show);
  assert.deepEqual(
    shown.map(t => [t.id, t.title, t.detail]),
    [
      [7, 'DataFrames added', '1.10.0'],
      [8, 'DataFrames removed', '1.10.0'],
      [9, 'Adding Nope: failed', shown[2].detail],
    ],
  );
  assert.equal(shown[2].detail, 'no package Nope; no registry has it · nothing was changed · from the Launcher');
  assert.equal((shown[2].actions as {label: string}[])[0].label, 'Details'); // the kit's: all of a refusal of several lines
});

test('a command refused while another one works: its own toast says it, and the other works on', () => {
  const shown: Record<string, unknown>[] = [];
  const show = (t: object) => (shown.push(t as Record<string, unknown>), 1);
  const added = [{kind: 'julia-package', name: 'DataFrames', version: '1.10.0', owners: ['you']}];
  expectEvent(1, 'package add julia DataFrames', runtimePackage('add', 'Adding DataFrames'));
  expectEvent(2, 'package install tools');
  const why = 'paperboat package add julia DataFrames is running; try again when it is done';
  noteEvent({event: 'packages.failed', package: 'tools', why, command: 'package install', from: 'launcher'} as never, show);
  noteEvent({event: 'packages.changed', kinds: ['julia-package'], added, removed: [], packages: [], from: 'launcher'} as never, show);
  assert.deepEqual(
    shown.map(t => [t.id, t.title]),
    [
      [2, "tools can't be installed"],
      [1, 'DataFrames added'],
    ],
  );
  assert.equal(shown[0].actions, undefined); // one line, which the toast has whole
});
