// Stand-ins for the installed apps, in a home of their own, that say what they were given: for the tests of the real
// entry (main.test.ts, service.test.ts).
import '../../../scripts/own-folders.mts';
import {chmodSync, existsSync, mkdirSync, mkdtempSync, readFileSync, realpathSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';

// a stand-in's server says which process it is
export const pidTo = (file: string) => `require('node:fs').writeFileSync(${JSON.stringify(file)}, String(process.pid));\n`;
const listen = (status: number) =>
  `const port = Number(process.argv[process.argv.indexOf('--port') + 1]);
require('node:http').createServer((q, r) => r.writeHead(${status}).end()).listen(port, '127.0.0.1');`;

// The module an installed Articula brings, in place of the real one: it answers with who it was told is asking and what
// reached it. `open` is its answer to a request from nobody.
const articulaModule = (seen: string, open: number) => `import fs from 'node:fs';
import http from 'node:http';
export const sharesTheHub = true;
export async function mountShared(root, grant, authenticate) {
  fs.writeFileSync(${JSON.stringify(join(seen, 'articula'))}, JSON.stringify({root, grant}));
  const server = http.createServer((q, r) => {
    const person = authenticate(q);
    if (!person) return r.writeHead(${open}).end();
    r.end(JSON.stringify({person, url: q.url, headers: q.headers}));
  });
  server.on('upgrade', (q, socket) => {
    socket.on('error', () => socket.destroy());
    if (!authenticate(q)) return socket.end('HTTP/1.1 401 Unauthorized\\r\\nConnection: close\\r\\n\\r\\n');
    socket.write('HTTP/1.1 101 Switching Protocols\\r\\nConnection: Upgrade\\r\\nUpgrade: websocket\\r\\nSec-WebSocket-Accept: x\\r\\n\\r\\n');
    socket.write(JSON.stringify({url: q.url, headers: q.headers}) + '\\n');
  });
  await new Promise(done => server.listen(0, '127.0.0.1', done));
  const close = () => {
    fs.writeFileSync(${JSON.stringify(join(seen, 'closed'))}, 'closed');
    server.closeAllConnections();
    server.close();
    throw Error('a module that fails on the way out');
  };
  return {port: server.address().port, close};
}
`;

// `before`: told the share's home before the share starts, to put people in its hub.
// `writes`: Malachite's server takes 6 s after SIGTERM to write a file, `written`, and only then ends.
// `says`: Julix, which runs in the share's process, prints a line, and Simplicial's server, which it starts, another.
export type More = {articula?: number; example?: boolean; writes?: boolean; says?: boolean; before?: (home: string) => void};
// 'new' shares the hub; 'leaves' is one that can also leave a file type to another app.
export type Julix = 'leaves' | 'new' | 'old';
export function installed(julix: Julix, more: More) {
  const dir = realpathSync(mkdtempSync(join(tmpdir(), 'share-')));
  const remove = () => rmSync(dir, {recursive: true, force: true});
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
  // a folder's own hub.json says which hub it is; a folder that is gone is none
  put(
    'malachite/server/hub.ts',
    "import {existsSync, readFileSync} from 'node:fs';\n" +
      'export const peek = (root: string) => {\n' +
      "  const own = [root + '/hub.json', root + '/.paperboat/hub.json'].find(file => existsSync(file));\n" +
      "  return own ? JSON.parse(readFileSync(own, 'utf8')) : existsSync(root) ? {id: 'h_test', name: 'Test'} : null;\n" +
      '};\n' +
      `export const exampleAbove = () => ${more.example ? "'An example'" : 'undefined'};\n`,
  );
  if (more.articula) put('articula/share/gateway.mjs', articulaModule(seen, more.articula));
  put(
    'malachite/server/shareCode.ts',
    "export const ensureCode = () => 'j'.repeat(25);\nexport const readCode = ensureCode;\n" +
      "export const spoken = (code: string) => code;\nexport const codeFile = () => 'code';\n",
  );
  put(
    'malachite/server/main.ts',
    `import fs from 'node:fs';
import http from 'node:http';
// its pid and port first: a test that sees what a new start was given (\`cells\`) reads those of that start
fs.writeFileSync(${JSON.stringify(join(seen, 'malachite.pid'))}, String(process.pid));
fs.writeFileSync(${JSON.stringify(join(seen, 'malachite.port'))}, process.argv[process.argv.indexOf('--port') + 1]);
fs.writeFileSync(${JSON.stringify(join(seen, 'cells'))}, process.env.PAPERBOAT_SHARE_CELLS ?? 'none');
fs.writeFileSync(${JSON.stringify(join(seen, 'path'))}, process.env.PATH ?? '');
${
  more.writes
    ? `process.on('SIGTERM', () => setTimeout(() => {
  fs.writeFileSync(${JSON.stringify(join(seen, 'written'))}, 'all of it');
  process.exit(0);
}, 6000));`
    : ''
}
// a test holds its start back by a file, until it takes it away
(function start() {
  if (fs.existsSync(${JSON.stringify(join(seen, 'hold'))})) return setTimeout(start, 50);
  http.createServer((q, r) => r.writeHead(403).end()).listen(Number(process.argv[process.argv.indexOf('--port') + 1]), '127.0.0.1');
})();
`,
  );
  // Simplicial's server writes down what it is told of running code
  const told = `require('node:fs').writeFileSync(${JSON.stringify(join(seen, 'engine'))}, process.env.PAPERBOAT_SHARE_RUN_CODE ?? 'none');\n`;
  // a test breaks its next start by a file
  const broken = `if (require('node:fs').existsSync(${JSON.stringify(join(seen, 'break-engine'))})) process.exit(1);\n`;
  const warns = more.says ? "process.stderr.write('simplicial-engine warns\\n');\n" : '';
  put(
    'simplicial/bin/simplicial-engine',
    '#!/usr/bin/env node\n' + broken + warns + pidTo(join(seen, 'engine.pid')) + told + listen(403),
    0o755,
  );
  // the station's server writes down its port, and its start is held back the same way, by a file of its own
  const station = `const fs = require('node:fs'), port = Number(process.argv[process.argv.indexOf('--port') + 1]);
fs.writeFileSync(${JSON.stringify(join(seen, 'scratchpad.port'))}, String(port));
(function start() {
  if (fs.existsSync(${JSON.stringify(join(seen, 'hold-station'))})) return setTimeout(start, 50);
  require('node:http').createServer((q, r) => r.writeHead(403).end()).listen(port, '127.0.0.1');
})();
`;
  put('simplicial/bin/paperboat-scratchpad', '#!/usr/bin/env node\n' + pidTo(join(seen, 'scratchpad.pid')) + station, 0o755);
  put(
    'julix/server/gateway.ts',
    `import fs from 'node:fs';
import http from 'node:http';
${julix === 'old' ? '' : 'export const sharesTheHub = true;'}
${julix === 'leaves' ? 'export const leaves = true;' : ''}
export async function mountShared(root: string, grant: unknown) {
  ${more.says ? "console.log('Julix server on ws://localhost:1');" : ''}
  fs.writeFileSync(${JSON.stringify(join(seen, 'grant'))}, JSON.stringify(grant));
  const server = http.createServer((q, r) => r.writeHead(401).end()).listen(0, '127.0.0.1');
  await new Promise(done => server.once('listening', done));
  return {port: (server.address() as {port: number}).port, scripts: () => [], close: () => server.close()};
}
`,
  );
  const said = (file: string) => (existsSync(join(seen, file)) ? readFileSync(join(seen, file), 'utf8') : undefined);
  more.before?.(home);
  return {dir, home, root, run: join(dir, 'run'), said, remove};
}
