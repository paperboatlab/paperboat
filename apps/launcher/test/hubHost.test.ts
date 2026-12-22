import {test} from 'node:test';
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import {mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {pathToFileURL} from 'node:url';
import {HUB_META_DIR, HUB_TOML_NAME} from '@paperboat/client';
import {allowedAppWindowTarget, createHubStateStore, parseGotoArgs, validateOpenHubFolder, writeWhole} from '../electron/hubHost.ts';

test('validateOpenHubFolder accepts only real hub directories', t => {
  const base = mkdtempSync(join(tmpdir(), 'pb-open-folder-'));
  t.after(() => rmSync(base, {recursive: true, force: true}));

  const hub = join(base, 'my-hub');
  mkdirSync(join(hub, HUB_META_DIR), {recursive: true});
  writeFileSync(join(hub, HUB_META_DIR, HUB_TOML_NAME), 'id = "h1"\nname = "My Hub"\n');

  const notHub = join(base, 'plain');
  mkdirSync(notHub, {recursive: true});

  const file = join(base, 'file.txt');
  writeFileSync(file, 'hi');

  assert.equal(validateOpenHubFolder(hub).ok, true);
  assert.deepEqual(validateOpenHubFolder(join(base, 'missing')).ok ? 'ok' : validateOpenHubFolder(join(base, 'missing')).reason, 'missing');
  assert.equal(validateOpenHubFolder('relative/path').ok ? 'ok' : validateOpenHubFolder('relative/path').reason, 'missing');
  assert.equal(validateOpenHubFolder(file).ok ? 'ok' : validateOpenHubFolder(file).reason, 'not_directory');
  assert.equal(validateOpenHubFolder(notHub).ok ? 'ok' : validateOpenHubFolder(notHub).reason, 'not_hub');
});

test('allowedAppWindowTarget allowlists localhost and saved remote hubs only', () => {
  const saved = [
    {id: 'r1', url: 'https://lab.example.org/h/lab1', hubId: 'lab1', name: 'Lab 1', lastConnectedAt: ''},
    {id: 'r2', url: 'http://127.0.0.1:30470/h/dev', hubId: 'dev', name: 'Dev', lastConnectedAt: ''},
  ];
  assert.deepEqual(allowedAppWindowTarget('http://127.0.0.1:30474/', saved), {kind: 'local'});
  const r1 = allowedAppWindowTarget('https://lab.example.org/h/lab1/malachite/', saved);
  assert.equal(r1?.kind, 'remote');
  assert.equal(r1?.kind === 'remote' ? r1.partition : '', 'persist:remote-hub-r1');
  const r2 = allowedAppWindowTarget('http://127.0.0.1:30470/h/dev/simplicial/', saved);
  assert.equal(r2?.kind, 'remote');

  assert.equal(allowedAppWindowTarget('https://evil.example.org/h/lab1/malachite/', saved), null);
  assert.equal(allowedAppWindowTarget('https://lab.example.org/h/other/malachite/', saved), null);
  assert.equal(allowedAppWindowTarget('http://lab.example.org/h/lab1/malachite/', saved), null);
  assert.equal(allowedAppWindowTarget('https://user:pw@lab.example.org/h/lab1/malachite/', saved), null);
});

test('createHubStateStore persists remote hubs, active scope, and caps recent hubs at 6', t => {
  const base = mkdtempSync(join(tmpdir(), 'pb-hub-state-'));
  t.after(() => rmSync(base, {recursive: true, force: true}));
  const store = createHubStateStore(join(base, 'hub-state.json'));

  assert.deepEqual(store.read(), {active: {kind: 'none'}, remoteHubs: [], recent: []});
  const saved = store.saveRemoteHub({url: 'https://lab.example.org/h/lab1/', name: 'Lab 1'});
  assert.equal(saved.url, 'https://lab.example.org/h/lab1');
  assert.throws(() => store.saveRemoteHub({url: 'http://lab.example.org/h/lab1'}));

  for (let i = 0; i < 8; i++) {
    store.setActive({kind: 'local', hub: {id: `h${i}`, name: `Hub ${i}`, path: `/hubs/h${i}`}});
  }
  const final = store.read();
  assert.equal(final.active.kind, 'local');
  assert.equal(final.recent.length, 6);
  assert.equal(final.remoteHubs.length, 1);

  store.setActive({kind: 'remote', hub: saved});
  assert.equal(store.read().active.kind, 'remote');
  const afterForget = store.removeRemoteHub(saved.url);
  assert.equal(afterForget.remoteHubs.length, 0);
  assert.equal(afterForget.active.kind, 'none');
  assert.equal(
    afterForget.recent.some(r => r.kind === 'remote' && r.url === saved.url),
    false,
  );
});

test('parseGotoArgs accepts --hubs and rejects --page hubs', () => {
  assert.deepEqual(parseGotoArgs(['--page', 'apps']), {page: 'apps'});
  assert.deepEqual(parseGotoArgs(['--hubs']), {hubs: true});
  assert.deepEqual(parseGotoArgs(['--page', 'runtimes', '--runtime', 'julia']), {page: 'runtimes', runtime: 'julia'});
  assert.equal(parseGotoArgs(['--page', 'hubs']), null);
});

test('writeWhole: a write that fails leaves the old file whole and no temporary file', {skip: process.platform === 'win32'}, t => {
  const base = mkdtempSync(join(tmpdir(), 'pb-write-whole-'));
  t.after(() => rmSync(base, {recursive: true, force: true}));
  const file = join(base, 'hub-state.json');
  writeWhole(file, 'old\n');
  assert.equal(readFileSync(file, 'utf8'), 'old\n');
  writeWhole(file, 'new\n');
  assert.equal(readFileSync(file, 'utf8'), 'new\n');

  // a disk with no room, as the system says it: a file size limit of one block, EFBIG at the first write past it
  const here = pathToFileURL(join(import.meta.dirname, '..', 'electron', 'hubHost.ts')).href;
  const code = `import {writeWhole} from ${JSON.stringify(here)};
    try { writeWhole(${JSON.stringify(file)}, 'x'.repeat(1 << 20)); console.log('written'); } catch (e) { console.log(e.code); }`;
  const said = execFileSync(
    'sh',
    ['-c', 'trap "" XFSZ; ulimit -f 1; exec "$@"', 'sh', process.execPath, ...process.execArgv, '--input-type=module', '-e', code],
    {
      encoding: 'utf8',
    },
  ).trim();
  assert.equal(said, 'EFBIG');
  assert.equal(readFileSync(file, 'utf8'), 'new\n', 'the old file is as it was');
  assert.deepEqual(readdirSync(base), ['hub-state.json'], 'no temporary file is left');
});
