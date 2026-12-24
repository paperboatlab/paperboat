import assert from 'node:assert/strict';
import test from 'node:test';
import {quoteWord as q} from '@paperboat/client/browser';
import {ignorePackageFromSelectedHub, makeCommand, sourcePaths} from '../src/makePackage.ts';

test('a hub source leaves its packages tree out, while folder sources keep matching paths', () => {
  const dry = {
    files: [{file: '/hub/lib/valve.kit'}, {file: '/hub/packages/old/old.kit'}, {file: '/hub/packages-old/notes.kit'}],
  };
  assert.deepEqual(sourcePaths(dry, '/hub', true), ['/hub/lib/valve.kit', '/hub/packages-old/notes.kit']);
  assert.deepEqual(
    sourcePaths(dry, '/hub', false),
    dry.files.map(file => file.file),
  );
});

test('package make resolves kit paths under the chosen source and scopes output to a hub or folder', () => {
  const hub = '/projects/Pump Study';
  assert.equal(
    makeCommand({name: 'valves', files: ['lib/valve.kit'], license: 'MIT'}, hub, hub),
    `package make ${q('valves')} ${q(`${hub}/lib/valve.kit`)} --hub ${q(hub)} --license ${q('MIT')}`,
  );
  assert.equal(
    makeCommand({name: 'valves', files: ['lib/valve.kit'], dry: true}, hub, hub),
    `package make ${q('valves')} ${q(`${hub}/lib/valve.kit`)} --dry-run --hub ${q(hub)}`,
  );
  assert.equal(
    makeCommand({name: 'valves', files: ['lib/valve.kit'], to: '/packages'}, hub, hub),
    `package make ${q('valves')} ${q(`${hub}/lib/valve.kit`)} --to ${q('/packages')}`,
  );
});

test('a same-hub package is not warned as an installed package from elsewhere', () => {
  const dry = {installed: {hub: 'Pump study'}};
  assert.deepEqual(ignorePackageFromSelectedHub(dry, 'Pump study'), {installed: null});
  assert.equal(ignorePackageFromSelectedHub(dry, 'Other hub'), dry);
});
