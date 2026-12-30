// An app's page as a PDF (window.paperboatWindow.printPdf), for its own Export: a local app's page and a remote hub's.
// Only for a press in the window, taken as the page asks and spent once it has drawn what goes on the paper.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {once} from 'node:events';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {join} from 'node:path';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-pdf-');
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

// a page that prints two sheets, neither of them on the screen: what `ready` draws is a third. `?paper=` names a size
// in its styles; without one the paper is the computer's
const page = (paper: string | null) => `<!doctype html><title>Probe</title><style>
${paper ? `@page { size: ${paper} }` : ''}
.sheet { display: none }
@media print { button { display: none } .sheet { display: block } .sheet ~ .sheet { break-before: page } }
</style>
<button style="margin-top: 120px">Export</button>
<div class="sheet">one</div><div class="sheet">two</div>
<script>
window.wait = 0;
window.answer = true;
window.drawn = 0;
window.ask = async () => {
  const bytes = await window.paperboatWindow.printPdf(async () => {
    await new Promise(done => setTimeout(done, window.wait));
    if (!window.drawn++) document.body.insertAdjacentHTML('beforeend', '<div class="sheet">three</div>');
    return window.answer;
  });
  return bytes && new TextDecoder('latin1').decode(bytes);
};
document.querySelector('button').onclick = () => (window.result = window.ask());
</script>`;

type Probe = {ask: () => Promise<string | null>; result: Promise<string | null>; drawn: number; wait: number; answer: boolean};
const set = (w: Page, what: Partial<Probe>) => w.evaluate(o => void Object.assign(window, o), what);
const drawn = (w: Page) => w.evaluate(() => (window as unknown as Probe).drawn);
/** Asked from no press of the person's. */
const unasked = (w: Page) => w.evaluate(() => (window as unknown as Probe).ask());
const press = async (w: Page) => {
  await w.getByRole('button', {name: 'Export'}).click();
  return w.evaluate(() => (window as unknown as Probe).result);
};
const sheets = (pdf: string) => pdf.match(/\/Type\s*\/Page(?![a-zA-Z])/g)?.length;
/** The paper's width and height in points. */
const paper = (pdf: string) =>
  /\/MediaBox\s*\[\s*0 0 ([\d.]+) ([\d.]+)/
    .exec(pdf)!
    .slice(1)
    .map(n => Math.round(Number(n)));

/** Within a point: Chromium rounds a paper's size to its own pixels. */
const near = (size: number[], want: number[]) => {
  for (const [i, n] of size.entries()) expect(Math.abs(n - want[i])).toBeLessThanOrEqual(1);
};

const openWindow = async (path: string) => {
  const next = app.waitForEvent('window');
  await launcher.evaluate(
    u => (window as unknown as {paperboat: {openWindow: (u: string, t: string) => void}}).paperboat.openWindow(u, 'Probe'),
    origin + path,
  );
  const w = await next;
  await w.waitForLoadState('load');
  return w;
};

test.beforeAll(async () => {
  server = http.createServer((req, res) =>
    res.writeHead(200, {'content-type': 'text/html'}).end(page(new URL(req.url!, 'http://x').searchParams.get('paper'))),
  );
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
  try {
    execFileSync(bin, ['daemon', 'stop'], {env, timeout: 60_000});
  } catch {}
  server.close();
  removeHome(home);
});

for (const [what, path] of [
  ["a local app's page", '/local/'],
  ["a remote hub's page", '/h/srv1/editor/'],
] as const) {
  test(`${what}: a PDF of what it prints, once for each press`, async () => {
    const w = await openWindow(path);

    expect(await unasked(w)).toBeNull();
    expect(await drawn(w)).toBe(0); // nothing is drawn for a print that won't be made

    const pdf = (await press(w))!;
    expect(pdf.startsWith('%PDF-')).toBe(true);
    expect(sheets(pdf)).toBe(3); // the page's print styles, with what `ready` drew
    const letter = await app.evaluate(({app}) =>
      'BZ CA CL CO CR GT MX NI PA PH PR SV US VE'.split(' ').includes(app.getLocaleCountryCode()),
    );
    near(paper(pdf), letter ? [612, 792] : [595, 842]);
    expect(await unasked(w)).toBeNull(); // the press is spent

    // given up: nothing, and the press with it
    await set(w, {answer: false});
    expect(await press(w)).toBeNull();
    await set(w, {answer: true});
    expect(await unasked(w)).toBeNull();

    // drawing for longer than a press counts
    await set(w, {wait: 6000});
    expect(sheets((await press(w))!)).toBe(3);
    await w.close();
  });
}

test("the page's own paper size stands", async () => {
  const w = await openWindow('/local/?paper=200mm%20100mm');
  near(paper((await press(w))!), [567, 283]); // 200 mm by 100 mm
  await w.close();
});
