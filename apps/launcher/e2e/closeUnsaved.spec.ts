// Closing an app's window while its page names unsaved files (electron/unsaved.ts, paperboat#698): the Launcher asks by
// name, in a view of its own over the window, with Save, Don't save and Cancel. For a local app's page and a remote
// hub's alike. A page that names no file is asked about as before (remoteWindow.spec.ts). Stop (a card's, a row's, Stop
// all) closes a session's windows the same way, asking as their × does, and only then ends it.

import {_electron as electron, expect, test, type ElectronApplication, type Locator, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import {chmodSync, mkdirSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import {createConnection} from 'node:net';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';
import {windowFits} from './windows.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-unsaved-');
const env = {
  ...process.env,
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_BACKENDS: 'native',
};
const args = [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])];

test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let launcher: Page;
let server: http.Server;
let origin = '';

// an app's page with unsaved work, as the kit's hook has it: the names said, the question kept while there are any, and
// a save that works, fails or never answers, as `mode` says
const PAGE = `<!doctype html><title>Probe</title><textarea></textarea><script>
window.mode = 'ok';
window.saves = 0;
const hold = e => e.preventDefault();
window.say = files => {
  removeEventListener('beforeunload', hold);
  if (files.length) addEventListener('beforeunload', hold);
  window.paperboatWindow.unsaved(files, async () => {
    window.saves++;
    if (window.mode === 'hang') await new Promise(() => {});
    if (window.mode === 'fail') throw new Error('model.mo: permission denied');
    window.say([]);
  });
};
window.say(['model.mo']);
</script>`;

const openWindow = async (path: string) => {
  const next = app.waitForEvent('window');
  await launcher.evaluate(
    u => (window as unknown as {paperboat: {openWindow: (u: string, t: string) => void}}).paperboat.openWindow(u, 'Probe'),
    origin + path,
  );
  const w = await next;
  await w.waitForLoadState('load');
  await w.locator('textarea').click(); // Chromium asks only after the person has done something in the page
  return w;
};
type Probe = {say: (files: string[]) => void; mode: string; saves: number};
const say = (w: Page, files: string[]) => w.evaluate(f => (window as unknown as Probe).say(f), files);
const mode = (w: Page, m: string) => w.evaluate(m => void ((window as unknown as Probe).mode = m), m);
const saves = (w: Page) => w.evaluate(() => (window as unknown as Probe).saves);
/** A close from outside the page: the window manager's, a quit. */
const close = async (w: Page) => (await app.browserWindow(w)).evaluate(b => b.close());
const over = () => app.windows().find(p => p.url().includes('over=unsaved'));
const asked = async () => {
  await expect.poll(() => !!over()).toBe(true);
  const page = over()!;
  await page.getByRole('dialog').waitFor();
  return page;
};
const gone = () => expect.poll(() => !!over()).toBe(false);
// a press that closes the view may still be under way when the view's page is gone
const press = (page: Page, name: string) =>
  page
    .getByRole('button', {name: new RegExp(`^${name}`)}) // by its start: a key's shortcut is part of its name
    .click()
    .catch((e: unknown) => {
      if (!String(e).includes('has been closed')) throw e;
    });
const keys = (page: Page) => page.locator('.dialog-actions button').allInnerTexts();

// apps of the tests' own, linked from a checkout, whose server serves the page above: their sessions are real ones
function checkout(name: string, label: string, port: number) {
  const dir = join(home, 'src', name);
  mkdirSync(join(dir, 'bin'), {recursive: true});
  mkdirSync(join(dir, 'page'));
  writeFileSync(join(dir, 'page/index.html'), PAGE.replace('<title>Probe</title>', `<title>${label}</title>`));
  writeFileSync(
    join(dir, 'app.toml'),
    `name = "${name}"\nlabel = "${label}"\ndescription = "${label}"\nlaunch = "bin/serve"\nport = ${port}\n`,
  );
  // no folder (the Start page) or one first, then --port
  writeFileSync(
    join(dir, 'bin/serve'),
    `#!/bin/sh\n[ "$1" = --port ] && set -- . "$@"\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory '${join(dir, 'page')}'\n`,
  );
  chmodSync(join(dir, 'bin/serve'), 0o755);
  cli('app', 'install', name, '--from', dir);
}
const cli = (...more: string[]) => execFileSync(bin, more, {env, timeout: 60_000}).toString();
const sessions = () => JSON.parse(cli('session', 'list', '--json')) as {id: string; app: string; url: string}[];
const running = () => sessions().map(s => s.app);
const freePort = () =>
  new Promise<number>(done => {
    const s = http.createServer().listen(0, '127.0.0.1', () => {
      const {port} = s.address() as AddressInfo;
      s.close(() => done(port));
    });
  });
const card = () => launcher.locator('.acard.app-drafts');
/** The card's Open, as a person opens an app: its window. */
const openCard = async () => {
  const next = app.waitForEvent('window');
  await card().getByRole('button', {name: 'Open', exact: true}).click();
  const w = await next;
  await w.waitForLoadState('load');
  await w.locator('textarea').click();
  return w;
};
/** Stop in the Active sessions row of an app, from the keys: the toasts can cover the row. */
const stopRow = (label: string) =>
  launcher.locator('table.table tr', {hasText: label}).getByRole('button', {name: 'Stop', exact: true}).press('Enter');

test.beforeAll(async () => {
  checkout('drafts', 'Drafts', await freePort());
  checkout('ledger', 'Ledger', await freePort());
  server = http.createServer((_req, res) => res.writeHead(200, {'content-type': 'text/html'}).end(PAGE));
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  origin = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;
  app = await electron.launch({args, env});
  launcher = await app.firstWindow();
  await launcher.evaluate(
    url => (window as unknown as {paperboat: {hubRemoteSave: (i: {url: string}) => Promise<unknown>}}).paperboat.hubRemoteSave({url}),
    `${origin}/h/srv1`,
  );
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const more of [
    ['session', 'stop', '--all'],
    ['daemon', 'stop'],
  ])
    try {
      cli(...more);
    } catch {}
  server.close();
  removeHome(home);
});

for (const [what, path] of [
  ["a local app's page", '/local/'],
  ["a remote hub's page", '/h/srv1/editor/'],
] as const) {
  test(`${what}: the question names the file, and a failed save keeps the window and says why`, async () => {
    const w = await openWindow(path);
    await close(w);
    let q = await asked();
    await expect(q.getByRole('dialog')).toHaveAccessibleName('Save changes to model.mo?');
    expect((await keys(q)).map(k => k.replace(/\s*Esc$/, ''))).toEqual(['Cancel', "Don't save", 'Save']);
    await expect(q.getByRole('button', {name: 'Save', exact: true})).toBeFocused();
    await windowFits(app, q, w);

    await press(q, 'Cancel');
    await gone();
    expect(w.isClosed()).toBe(false);
    expect(await saves(w)).toBe(0);

    await mode(w, 'fail');
    await close(w);
    q = await asked();
    await press(q, 'Save');
    await expect(q.getByRole('alert')).toHaveText('Not saved: model.mo: permission denied');
    const ink = (l: Locator) => l.evaluate(e => getComputedStyle(e).color);
    expect(await ink(q.getByRole('alert'))).not.toBe(await ink(q.locator('.dialog-body > p').first())); // an error's colour
    await close(w); // ignored: the answer to the question holds
    expect(w.isClosed()).toBe(false);
    expect(app.windows().filter(p => p.url().includes('over=unsaved'))).toHaveLength(1);

    await mode(w, 'ok');
    const closed = w.waitForEvent('close');
    await press(q, 'Save');
    await closed;
    await gone();
  });
}

test("several files are listed, the page can't take the question away, and Don't save closes", async () => {
  const w = await openWindow('/h/srv1/editor/');
  await say(w, ['model.mo', 'notes.md', '<img src=x onerror=alert(1)>']);
  await close(w);
  const q = await asked();
  await expect(q.getByRole('dialog')).toHaveAccessibleName('Save changes to 3 files?');
  await expect(q.getByRole('listitem')).toHaveText(['model.mo', 'notes.md', '<img src=x onerror=alert(1)>']); // text
  await expect(q.getByRole('img')).toHaveCount(0);
  // each with its type's icon in that type's colour, as the file tree draws it
  const icons = q.getByRole('listitem').locator('.file-icon');
  await expect(icons.locator('svg')).toHaveCount(3);
  await expect(icons.nth(0)).toHaveAttribute('style', /--file-articula/);
  await expect(icons.nth(1)).toHaveAttribute('style', /--file-steel/);
  await expect(icons.nth(2)).toHaveAttribute('style', /--file-slate/); // no ending it knows: a plain file
  // a reload of the page under it: the page stays, and so does the question
  await w.evaluate(() => void setTimeout(() => location.reload()));
  await w.waitForTimeout(500);
  await expect(q.getByRole('dialog')).toBeVisible();
  const closed = w.waitForEvent('close');
  await press(q, "Don't save");
  await closed;
  await gone();
});

test('a save that never answers can be given up', async () => {
  const w = await openWindow('/h/srv1/editor/');
  await mode(w, 'hang');
  await close(w);
  const q = await asked();
  await press(q, 'Save');
  await expect(q.getByRole('button', {name: "Don't save"})).toBeDisabled();
  await press(q, 'Cancel');
  await gone();
  expect(w.isClosed()).toBe(false);
  await close(w);
  const again = await asked();
  const closed = w.waitForEvent('close');
  await press(again, "Don't save");
  await closed;
});

test('a window whose files were saved meanwhile closes without a question', async () => {
  const w = await openWindow('/local/');
  await say(w, []);
  const closed = w.waitForEvent('close');
  await close(w);
  await closed;
  expect(over()).toBeUndefined();
});

test("Stop on an app's card asks as the window's × does: Cancel keeps the window and its session", async () => {
  const stop = card().getByRole('button', {name: 'Stop', exact: true});
  const w = await openCard();
  await stop.click();
  let q = await asked();
  await expect(q.getByRole('dialog')).toHaveAccessibleName('Save changes to model.mo?');
  await press(q, 'Cancel');
  await gone();
  await launcher.waitForTimeout(1000); // no stop on its way
  expect(w.isClosed()).toBe(false);
  expect(running()).toEqual(['drafts']);
  const closed = w.waitForEvent('close');
  await stop.click();
  q = await asked();
  expect(running()).toEqual(['drafts']); // not ended under the question
  await press(q, "Don't save");
  await closed;
  await expect.poll(running).toEqual([]);
  await expect(stop).toHaveCount(0);
});

test("a row's Stop asks a busy window first: Keep open keeps it, Close anyway ends the session", async () => {
  const w = await openCard();
  await say(w, []); // no file to name: busy, as a page with a run going is
  await w.evaluate(() => addEventListener('beforeunload', e => e.preventDefault()));
  const answer = (n: number) =>
    app.evaluate(({dialog}, n) => {
      const g = globalThis as {asked?: string};
      dialog.showMessageBoxSync = ((_w: unknown, o: {message: string}) => ((g.asked = o.message), n)) as typeof dialog.showMessageBoxSync;
    }, n);
  const message = () => app.evaluate(() => (globalThis as {asked?: string}).asked);
  await answer(0); // Keep open
  await stopRow('Drafts');
  await expect.poll(message).toBe('Drafts is still working');
  await launcher.waitForTimeout(1000);
  expect(w.isClosed()).toBe(false);
  expect(running()).toEqual(['drafts']);
  await answer(1); // Close anyway
  const closed = w.waitForEvent('close');
  await stopRow('Drafts');
  await closed;
  await expect.poll(running).toEqual([]);
});

test('Stop all asks window by window: what is kept goes on, what was closed stays closed, the rest is stopped', async () => {
  const one = await openCard();
  const next = app.waitForEvent('window');
  await launcher.evaluate(
    u => (window as unknown as {paperboat: {openWindow: (u: string, t: string) => void}}).paperboat.openWindow(u, 'Drafts'),
    sessions()[0].url,
  );
  const two = await next;
  await two.waitForLoadState('load');
  cli('app', 'open', 'ledger', '--start', '--no-open'); // as from a terminal: no window
  expect(running().sort()).toEqual(['drafts', 'ledger']);
  await launcher.getByRole('button', {name: 'Stop all'}).click();
  const first = await asked();
  await press(first, "Don't save");
  await expect.poll(() => first.isClosed()).toBe(true);
  await press(await asked(), 'Cancel'); // the second window's
  await gone();
  await expect.poll(running).toEqual(['drafts']); // the one with no window is stopped
  expect([one.isClosed(), two.isClosed()].sort()).toEqual([false, true]);
  const left = one.isClosed() ? two : one;
  const closed = left.waitForEvent('close');
  await stopRow('Drafts');
  await press(await asked(), "Don't save");
  await closed;
  await expect.poll(running).toEqual([]);
});

/** A request on the Launcher's socket, as the CLI sends it, and its answer. */
const ask = async (op: string, args: object) => {
  const sock = (await app.evaluate(() => process.env.PAPERBOAT_LAUNCHER_SOCKET))!;
  return new Promise<{ok: boolean; result?: unknown}>((done, fail) => {
    let got = '';
    const c = createConnection(sock, () => c.write(JSON.stringify({id: 1, op, args}) + '\n'));
    c.setEncoding('utf8')
      .on('data', (d: string) => {
        got += d;
        if (got.includes('\n')) c.end(), done(JSON.parse(got));
      })
      .on('error', fail);
  });
};

test("--reopen: an app's windows close as their × closes them, and one kept open says so", async () => {
  const w = await openCard();
  const url = w.url();
  let answer = ask('close', {app: 'drafts'});
  await press(await asked(), 'Cancel');
  expect(await answer).toEqual({id: 1, ok: true, result: {closed: false, windows: []}});
  expect(w.isClosed()).toBe(false);
  await gone();
  const closed = w.waitForEvent('close');
  answer = ask('close', {app: 'drafts'});
  await press(await asked(), "Don't save");
  await closed;
  expect(await answer).toEqual({id: 1, ok: true, result: {closed: true, windows: [url]}});
  expect(await ask('close', {app: 'ledger'})).toEqual({id: 1, ok: true, result: {closed: true, windows: []}});
});

test('--reopen: a command an app hands over runs as a job, in sight, and nothing else is run', async () => {
  expect((await ask('job', {args: ['app', 'remove', 'drafts', '--reopen']})).ok).toBe(false);
  expect((await ask('job', {args: ['app', 'update', 'drafts', '--reopen']})).ok).toBe(true);
  await expect(launcher.locator('.toast', {hasText: 'Drafts'}).first()).toBeVisible();
});

// last: a quit closes the Launcher's other windows too
test('a quit waits for the answer, and goes on once the files are saved', async () => {
  const w = await openWindow('/local/');
  const quit = () => app.evaluate(({app}) => void setImmediate(() => app.quit()));
  await quit();
  await press(await asked(), 'Cancel');
  await gone();
  expect(w.isClosed()).toBe(false);
  await quit();
  const q = await asked();
  const exited = app.waitForEvent('close');
  await press(q, 'Save');
  await exited;
});
