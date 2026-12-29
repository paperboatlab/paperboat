// Ten windows of one app: each holds its event stream for as long as it is open, and a browser would keep only six
// requests open to one address. The app is a made-up one, a page that follows its server.
import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {createServer} from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-many-');
const env = {...process.env, PAPERBOAT_BIN: bin, PAPERBOAT_HOME: home, PAPERBOAT_RUNTIME_DIR: join(home, 'run')};
const server = createServer((req, res) => {
  if (req.url === '/events') return void res.writeHead(200, {'content-type': 'text/event-stream'}).write('data: heard\n\n');
  res
    .writeHead(200, {'content-type': 'text/html'})
    .end(
      `<!doctype html><title>Many</title><p id="said">nothing yet</p>` +
        `<script>new EventSource('/events').onmessage = e => (document.getElementById('said').textContent = e.data)</script>`,
    );
});
let url: string;
let app: ElectronApplication;

test.beforeAll(async () => {
  await new Promise<void>(done => server.listen(0, '127.0.0.1', done));
  url = `http://127.0.0.1:${(server.address() as AddressInfo).port}/`;
  app = await electron.launch({args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])], env});
  await app.firstWindow();
});

test.afterAll(async () => {
  await closeLauncher(app);
  server.closeAllConnections();
  server.close();
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 15_000});
  } catch {}
  removeHome(home);
});

test('ten windows of one app all hear their server, and the first still gets an answer', async () => {
  const windows: Page[] = [];
  for (let i = 1; i <= 10; i++) {
    const opened = app.waitForEvent('window');
    // as a second start of the Launcher hands a window over
    await app.evaluate(
      ({app}, to) => app.emit('second-instance', {}, [], '/', {argv: ['electron', '--open', to, '--title', 'Many']}),
      `${url}?n=${i}`,
    );
    const page = await opened;
    await expect(page.locator('#said'), `window ${i}`).toHaveText('heard', {timeout: 10_000});
    windows.push(page);
  }
  expect(await windows[0]!.evaluate(() => fetch('/', {signal: AbortSignal.timeout(5000)}).then(r => r.status))).toBe(200);
});
