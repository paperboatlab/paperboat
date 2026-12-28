// A shared hub's page in a browser: its build (scripts/page.ts) and what stands in for the Launcher's window
// (src/webBridge.ts). The page against a real gateway: apps/share's tests.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {after, test} from 'node:test';
import {buildWebPage} from '../scripts/page.ts';
import {hubFetch, webBridge} from '../src/webBridge.ts';

const stored = new Map<string, string>();
const went: string[] = [];
let answer = 200;
const asked: RequestInit[] = [];
Object.assign(globalThis, {
  localStorage: {
    getItem: (k: string) => stored.get(k) ?? null,
    setItem: (k: string, v: string) => void stored.set(k, v),
    removeItem: (k: string) => void stored.delete(k),
  },
  location: {
    href: 'https://hub.example/h/a1/',
    origin: 'https://hub.example',
    assign: (url: string) => went.push(url),
    reload: () => went.push('reload'),
  },
  window: {addEventListener: () => {}, removeEventListener: () => {}},
  fetch: async (_url: string, init: RequestInit) => (asked.push(init), new Response('{}', {status: answer})),
});

const out = fs.mkdtempSync(path.join(os.tmpdir(), 'pb-web-page-'));
after(() => fs.rmSync(out, {recursive: true, force: true}));

test('the page builds with its script, style, fonts and marks, and runs only its own script files', async () => {
  await buildWebPage(out);
  const files = fs.readdirSync(out).sort();
  assert.deepEqual(files, ['fonts', 'index.html', 'main.css', 'main.js', 'marks']);
  const html = fs.readFileSync(path.join(out, 'index.html'), 'utf8');
  assert.match(html, /script-src 'self'; object-src 'none'; base-uri 'none'/);
  assert.equal(html.match(/<script/g)!.length, 1);
  assert.match(html, /<script type="module" src="main\.js"><\/script>/);
});

test('an app opens in this tab, and nothing of another address', () => {
  const b = webBridge();
  b.openWindow('https://hub.example/h/a1/malachite/', 'Malachite');
  b.openWindow('https://elsewhere.example/h/a1/malachite/', 'Malachite');
  b.openWindow('javascript:alert(1)', 'no');
  assert.deepEqual(went.splice(0), ['https://hub.example/h/a1/malachite/']);
});

test('the browser keeps how the page looks and nothing else', async () => {
  const b = webBridge();
  await b.settingsSet({theme: 'dark', 'launcher.updates': 'auto', otherFiles: 'straight'});
  b.settingsFlush({scale: 1.25, hub: 'Lab notes'});
  await new Promise(r => setImmediate(r));
  assert.deepEqual([...stored.keys()], ['paperboat.hub-page.settings']);
  const {rev, ...kept} = JSON.parse(stored.get('paperboat.hub-page.settings')!);
  assert.deepEqual(kept, {theme: 'dark', scale: 1.25});
  assert.equal(typeof rev, 'number');
});

test('nothing of this computer is there to ask', async () => {
  const b = webBridge();
  assert.equal(b.browser, true);
  assert.equal((await b.call(['hub', 'list'], true, () => {})).ok, false);
  assert.equal(await b.pickFolder('A folder'), null);
  assert.equal(await b.invitationCurrent(), null);
});

test('a request goes with this sign-in, and one the hub no longer takes loads the page again', async () => {
  answer = 200;
  await hubFetch('https://hub.example/h/a1/api/launcher/apps', {credentials: 'include'});
  assert.equal(asked.at(-1)!.credentials, 'same-origin');
  assert.deepEqual(went, []);
  answer = 401;
  await hubFetch('https://hub.example/h/a1/api/launcher/apps');
  assert.deepEqual(went.splice(0), ['reload']);
});
