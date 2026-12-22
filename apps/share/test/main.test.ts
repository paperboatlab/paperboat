// What `paperboat share` gives the apps it starts, with and without --run-code and with the settings that are gone:
// the real entry, with stand-ins for the installed apps that say what they were given.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, realpathSync, rmSync, writeFileSync} from 'node:fs';
import net from 'node:net';
import {tmpdir} from 'node:os';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

const listen = (status: number) =>
  `const port = Number(process.argv[process.argv.indexOf('--port') + 1]);
require('node:http').createServer((q, r) => r.writeHead(${status}).end()).listen(port, '127.0.0.1');`;

function installed(t: TestContext, julix: 'new' | 'old') {
  const dir = realpathSync(mkdtempSync(join(tmpdir(), 'share-main-')));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  const home = join(dir, 'home'),
    root = join(dir, 'hub'),
    seen = join(dir, 'seen');
  const put = (file: string, text: string, mode?: number) => {
    mkdirSync(join(home, 'apps', file, '..'), {recursive: true});
    writeFileSync(join(home, 'apps', file), text);
    if (mode) chmodSync(join(home, 'apps', file), mode);
  };
  mkdirSync(root);
  mkdirSync(seen);
  put(
    'malachite/server/hub.ts',
    "export const peek = () => ({id: 'h_test', name: 'Test'});\nexport const exampleAbove = () => undefined;\n",
  );
  put(
    'malachite/server/shareCode.ts',
    "export const ensureCode = () => 'j'.repeat(25);\nexport const readCode = ensureCode;\n" +
      "export const spoken = (code: string) => code;\nexport const codeFile = () => 'code';\n",
  );
  put(
    'malachite/server/main.ts',
    `import fs from 'node:fs';
import http from 'node:http';
fs.writeFileSync(${JSON.stringify(join(seen, 'cells'))}, process.env.PAPERBOAT_SHARE_CELLS ?? 'none');
http.createServer((q, r) => r.writeHead(403).end()).listen(Number(process.argv[process.argv.indexOf('--port') + 1]), '127.0.0.1');
`,
  );
  for (const bin of ['simplicial-engine', 'paperboat-scratchpad'])
    put('simplicial/bin/' + bin, '#!/usr/bin/env node\n' + listen(403), 0o755);
  put(
    'julix/server/gateway.ts',
    `import fs from 'node:fs';
import http from 'node:http';
${julix === 'new' ? 'export const sharesTheHub = true;' : ''}
export async function mountShared(root: string, grant: unknown) {
  fs.writeFileSync(${JSON.stringify(join(seen, 'grant'))}, JSON.stringify(grant));
  const server = http.createServer((q, r) => r.writeHead(401).end()).listen(0, '127.0.0.1');
  await new Promise(done => server.once('listening', done));
  return {port: (server.address() as {port: number}).port, scripts: () => [], close: () => server.close()};
}
`,
  );
  const said = (file: string) => (existsSync(join(seen, file)) ? readFileSync(join(seen, file), 'utf8') : undefined);
  return {home, root, said};
}

async function share(t: TestContext, args: string[] = [], env: NodeJS.ProcessEnv = {}, julix: 'new' | 'old' = 'new') {
  const apps = installed(t, julix);
  const probe = net.createServer().listen(0, '127.0.0.1');
  await once(probe, 'listening');
  const port = (probe.address() as net.AddressInfo).port;
  probe.close();
  await once(probe, 'close');
  const clean = {...process.env};
  for (const name of ['PAPERBOAT_SHARE_JULIX', 'PAPERBOAT_SHARE_CELLS', 'PAPERBOAT_BIN']) delete clean[name];
  const child = spawn(process.execPath, [fileURLToPath(new URL('../src/main.ts', import.meta.url)), apps.root, ...args], {
    env: {...clean, ...env, PAPERBOAT_HOME: apps.home, PAPERBOAT_SHARE_PORT: String(port)},
  });
  const ended = once(child, 'exit');
  t.after(async () => {
    child.kill();
    await ended;
  });
  let out = '',
    err = '';
  child.stderr.on('data', d => (err += d));
  await new Promise<void>((done, fail) => {
    child.stdout.on('data', d => {
      out += d;
      if (out.includes('Developer code')) done();
    });
    child.once('exit', () => fail(Error('share ended: ' + err)));
  });
  return {out, err, grant: apps.said('grant'), cells: apps.said('cells'), home: apps.home};
}

const warning =
  'Running code is on: anyone who signs in can run any code on this computer, as your user.\n' +
  'Give the code only to people you trust with this computer.\nDeveloper code';

test('without --run-code no app is given a way to run code', async t => {
  const s = await share(t);
  assert.equal(JSON.parse(s.grant!).execute, false);
  assert.equal(s.cells, 'none');
  assert.doesNotMatch(s.out, /Running code is on/);
  assert.equal(s.err, '');
});

test('--run-code is the one permission for Julix and for cells, said above the code', async t => {
  const s = await share(t, ['--run-code']);
  assert.equal(JSON.parse(s.grant!).execute, true);
  const cells = JSON.parse(s.cells ?? '{}');
  assert.deepEqual(Object.keys(cells), ['root', 'hub', 'execute']);
  assert.equal(cells.execute, 'julia');
  assert.ok(s.out.includes(warning), s.out);
});

test("Julix is given the share's own folder for what guests run, apart from the host's runs", async t => {
  const s = await share(t, ['--run-code']);
  const {home} = JSON.parse(s.grant!);
  assert.equal(dirname(home), join(s.home, 'cache', 'shares'));
  assert.ok(existsSync(home));
});

test('the script list is gone: a host who still sets one does not give the whole hub in Julix unawares', async t => {
  for (const args of [[], ['--run-code']]) {
    const s = await share(t, args, {PAPERBOAT_SHARE_JULIX: '{"files":["one.jl"]}'});
    assert.equal(s.grant, undefined);
    assert.match(s.err, /^Julix is not shared: the script list is gone\. Unset PAPERBOAT_SHARE_JULIX /);
  }
});

test('the old setting for cells allows nothing', async t => {
  const s = await share(t, [], {PAPERBOAT_SHARE_CELLS: '{"execute":"julia"}'});
  assert.equal(s.cells, 'none');
  assert.equal(JSON.parse(s.grant!).execute, false);
  assert.match(s.err, /^PAPERBOAT_SHARE_CELLS is gone/);
});

test('a Julix that was not updated is left out and said so', async t => {
  const s = await share(t, ['--run-code'], {}, 'old');
  assert.equal(s.grant, undefined);
  assert.equal(s.err, 'Julix is not shared. Update Julix to share it.\n');
});
