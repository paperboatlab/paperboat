import assert from 'node:assert/strict';
import test from 'node:test';
import {quoteWord as q} from '@paperboat/client/browser';
import {kitToast} from '@paperboatlab/ui';
import {makeFeedback} from '../src/makeFeedback.ts';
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

test('Make progress stays a catalogued kit message and retains its working accessibility and actions', () => {
  const actions = [{label: 'Save as .pbpkg…', run: () => {}}];
  const notice = makeFeedback(
    {
      id: 12,
      msg: 'kit.msg.package-installing',
      title: 'Making tools',
      detail: 'made in /hub/packages/tools · installing: installing demo-kit',
      state: 'working',
      actions,
    },
    {
      package: {name: 'tools', version: '0.1.0', place: '/hub/packages/tools', file: 'tools-0.1.0.pbpkg', count: '1 app package'},
      progress: 'installing demo-kit',
    },
  );
  const toast = kitToast(notice.id, notice.params);
  assert.equal(toast.msg, 'kit.msg.package-installing');
  assert.equal(toast.title, 'Making tools');
  assert.equal(toast.detail, 'made in /hub/packages/tools · installing: installing demo-kit');
  assert.equal(notice.metadata.id, 12);
  assert.equal(notice.metadata.state, 'working');
  assert.equal(notice.metadata.actions, actions);
});

test('Make failure keeps the kit error message and full CLI details on the failure adapter', () => {
  const failure = {
    kind: 'make' as const,
    name: 'tools',
    title: "tools can't be made",
    error: 'the folder is already there\nno files written',
  };
  const notice = makeFeedback(
    {msg: 'kit.msg.package-not-made', title: "tools can't be made", detail: 'the folder is already there'},
    {failure},
  );
  const toast = kitToast(notice.id, notice.params);
  assert.equal(toast.msg, 'kit.msg.package-not-made');
  assert.equal(toast.title, "tools can't be made");
  assert.equal(toast.detail, 'the folder is already there · nothing was written');
  assert.equal(notice.failure, failure);
});
