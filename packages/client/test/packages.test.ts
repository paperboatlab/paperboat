import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createClient} from '../src/client.ts';
import {fakeTransport} from '../src/fake.ts';
import {eventForApp, packageNote, refusalReason} from '../src/packages.ts';

const status = (n: number) => ({
  packages: Array.from({length: n}, (_, i) => ({name: `p${i}`, version: '1.0.0', addons: []})),
  loose: [],
  waiting: [],
  kinds: [],
});
const changed = {
  event: 'packages.changed',
  kinds: ['julia-package'],
  added: [{kind: 'julia-package', name: 'ControlSystems', version: '1.10.2', owners: ['control']}],
  removed: [],
  packages: [{name: 'control', version: '0.3.1', was: '0.3.0'}],
  from: 'launcher',
};
const failed = {
  event: 'packages.failed',
  package: 'robotics-lab',
  why: 'RigidBodyDynamics needs StaticArrays 2; you have 1.9',
  command: 'package install',
  from: 'terminal',
};

test('package status: read when asked, and again on each packages event', async () => {
  let n = 1;
  const t = fakeTransport({'package status': () => status(n), 'runtime ps': []});
  const c = createClient(t);
  assert.equal(c.getState().packages, null);
  await c.refresh({packages: true});
  assert.equal(c.getState().packages?.packages.length, 1);
  const stop = c.watch();
  n = 2;
  t.emit(changed);
  await new Promise(r => setTimeout(r, 10));
  assert.equal(c.getState().packages?.packages.length, 2);
  n = 3;
  t.emit({event: 'runtime.started'}); // not a package event: no read
  await new Promise(r => setTimeout(r, 10));
  assert.equal(c.getState().packages?.packages.length, 2);
  stop();
});

test('an event in words: what changed, how many app packages, where it started', () => {
  assert.deepEqual(packageNote(changed), {title: 'control 0.3.1 installed', detail: '1 app package · from the Launcher', failed: false});
  assert.deepEqual(packageNote({...changed, packages: [{name: 'control', version: '', was: '0.3.0'}], added: [], removed: changed.added}), {
    title: 'control removed',
    detail: '1 app package · from the Launcher',
    failed: false,
  });
  assert.deepEqual(packageNote({...changed, packages: [{name: 'control', version: '0.3.0', was: ''}], from: 'terminal'}), {
    title: 'control 0.3.0 installed',
    detail: '1 app package · from the terminal',
    failed: false,
  });
  assert.equal(packageNote({...changed, from: 'tui:4242'})!.detail, '1 app package · from the terminal'); // the TUI is a terminal too
  // one that only waited has no app package here: nothing is counted
  assert.deepEqual(
    packageNote({...changed, packages: [{name: 'pond', label: 'Pond', version: '', was: '0.1.0'}], added: [], removed: []}),
    {
      title: 'Pond removed',
      detail: 'from the Launcher',
      failed: false,
    },
  );
  assert.deepEqual(
    packageNote({...changed, packages: [], added: [{kind: 'toolkit', name: 'my-blocks', version: '', owners: []}], from: 'julix'}),
    {title: 'my-blocks added', detail: 'toolkit · from julix', failed: false},
  );
  // by its label, when the event says one
  const labelled = {...changed, packages: [{name: 'levelview', label: 'Level view', version: '0.3.1', was: ''}]};
  assert.equal(packageNote(labelled)!.title, 'Level view 0.3.1 installed');
  assert.equal(packageNote({...failed, label: 'Robotics lab'})!.title, "Robotics lab can't be installed");
  // installed with a hub in use: what its needs got, or why they didn't
  const said = (hub: object) => packageNote({...changed, hub})!.detail;
  assert.equal(said({name: 'Tank', listed: true, state: 'added', range: '^0.3.1'}), '1 app package · added to Tank · from the Launcher');
  assert.equal(
    said({name: 'Tank', listed: true, state: 'changed', range: '^0.3.1', was: '^0.2'}),
    '1 app package · Tank now asks for ^0.3.1 · from the Launcher',
  );
  assert.equal(said({name: 'Tank', listed: true, state: 'listed', range: '^0.3'}), '1 app package · from the Launcher');
  assert.equal(
    said({name: 'Tank', listed: false, why: 'hub.toml is read-only'}),
    '1 app package · Tank doesn’t list it: hub.toml is read-only · from the Launcher',
  );
  // an app by its label, when the caller knows it (paperboat starts an app's server with PAPERBOAT_FROM=<app>)
  assert.equal(packageNote({...changed, from: 'julix'}, a => (a === 'julix' ? 'Julix' : undefined))!.detail, '1 app package · from Julix');
  assert.match(packageNote({...failed, from: 'julix'}, () => 'Julix')!.detail, /· from Julix$/);
  assert.deepEqual(packageNote(failed), {
    title: "robotics-lab can't be installed",
    detail: 'RigidBodyDynamics needs StaticArrays 2; you have 1.9 · nothing was changed · from the terminal',
    failed: true,
    why: failed.why,
  });
  // the resolve check's refusal, as the CLI says it: the resolver's words, never the CLI's first line, and the whole for Details
  const check =
    "robotics-lab 1.0.0 was not installed: RigidBodyDynamics can't be installed: it conflicts with your packages, or can't be resolved; nothing was changed:\n" +
    'RigidBodyDynamics needs StaticArrays 2; you have 1.9 (from control)\n';
  const note = packageNote({...failed, why: check, from: 'julix'})!;
  assert.equal(note.detail, 'RigidBodyDynamics needs StaticArrays 2; you have 1.9 (from control) · nothing was changed · from julix');
  assert.equal(note.why, check);
  assert.doesNotMatch(note.detail, /every folder|conflicts with your packages/);
  assert.equal(refusalReason('plots is needed by tools; nothing was changed'), 'plots is needed by tools');
  // a command while another one changes packages (pb#351, NEW-3): the Launcher says the CLI's words whole, the holder named
  assert.equal(
    refusalReason('paperboat: paperboat package update qa-crayons is running; try again when it is done\n'),
    'paperboat package update qa-crayons is running; try again when it is done',
  );
  assert.equal(refusalReason(''), '');
  // a job's whole output (the TUI's): the CLI's progress lines first, its refusal after `paperboat: ` (pb#323)
  assert.equal(
    refusalReason(
      'checking six against your packages (python)…\n' +
        "paperboat: qa-broken 0.1.0 was not installed: six can't be installed: it conflicts with your packages, or can't be resolved; nothing was changed:\n" +
        'ERROR: Could not find a version that satisfies the requirement six==9 (from versions: none)\n',
    ),
    'ERROR: Could not find a version that satisfies the requirement six==9 (from versions: none)',
  );
  assert.equal(refusalReason('checking plots…\npaperboat: plots is needed by tools; nothing was changed'), 'plots is needed by tools');
  // Pkg's log of a conflict: its first line, without the head of the log under it
  assert.equal(
    refusalReason(
      "paperboat: DataStructures can't be installed: it conflicts with your packages, or can't be resolved; nothing was changed:\n" +
        'Unsatisfiable requirements detected for package OrderedCollections [bac558e1]:\n OrderedCollections [bac558e1] log:\n ├─possible versions are: 1.0.0 - 1.8.1 or uninstalled\n',
    ),
    'Unsatisfiable requirements detected for package OrderedCollections [bac558e1]',
  );
  // pip's words: its error, without the line that opens what caused it, and whole however long it is
  const pip = 'Cannot install numpy==1.26.4 and scipy==1.17.0 because these package versions have conflicting dependencies.';
  assert.equal(
    refusalReason(
      `numpy can't be installed: nothing was changed:\n${pip}\nThe conflict is caused by:\nscipy 1.17.0 depends on numpy>=2.0\n`,
    ),
    pip,
  );
  assert.equal(refusalReason(`${'long '.repeat(60)}line`), `${'long '.repeat(60)}line`);
  // a refusal that says nothing of what was changed: still after its progress lines (pb#687)
  assert.equal(
    refusalReason('checking https://example.invalid/kit.git…\npaperboat: kit needs a paperboat-package.toml at its root\n'),
    'kit needs a paperboat-package.toml at its root',
  );
  assert.equal(packageNote({...failed, command: 'package update'})!.title, "robotics-lab can't be updated");
  assert.equal(packageNote({...failed, command: 'package remove'})!.title, "robotics-lab can't be removed");
  assert.equal(packageNote({event: 'runtime.started'}), null);
});

test('an app hears the changes to the kinds it uses, and every refusal', () => {
  assert.equal(eventForApp(changed, ['julia-package']), true);
  assert.equal(eventForApp(changed, ['toolkit']), false);
  assert.equal(eventForApp(failed, ['toolkit']), false, 'nothing changed');
  assert.equal(eventForApp({event: 'runtime.started'}, ['julia-package']), false);
});
