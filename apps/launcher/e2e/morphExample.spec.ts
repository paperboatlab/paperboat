// Morph mode inside an example hub (QA of Morph mode, 2026-12-08: X1-X4): `paperboat example open hubs/lab` opens it in
// one app; that app's file of another app morphs the window into the other app on the example, as the apps do
// (`paperboat app open <app> <the example's folder> --no-open`, then the page goes there with ?morph=), and the other
// app is started as the example (PAPERBOAT_EXAMPLE, read-only with its banner), not on a plain folder. Then Back.
// The real CLI (build/paperboat) and two stand-in apps of the test's own (named malachite and julix, as a hub opens in
// Malachite), installed with `app install --from`, whose
// servers say what they were told and do what an app's server does for a morph.

import {_electron as electron, expect, test, type ElectronApplication} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {chmodSync, mkdirSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {closeLauncher, tempHome, removeHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-morph-ex-');
const data = join(home, 'data'),
  examples = join(home, 'examples'),
  lab = join(examples, 'hubs', 'lab');
const env = {
  ...process.env,
  PAPERBOAT_BIN: bin,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_EXAMPLES_DIR: examples,
  PAPERBOAT_BACKENDS: 'native',
  XDG_DATA_HOME: join(home, 'xdg'),
};
const cli = (...a: string[]) => execFileSync(bin, a, {env, encoding: 'utf8', timeout: 60_000});
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;

// An app's server, as the real ones are for a morph: its page says which app it is, on what, and as which example
// ($PAPERBOAT_EXAMPLE); POST /open asks the CLI for the other app's page on this same folder (--no-open), and the page
// goes there with ?open=<file>&morph=<app>, as the kit's openElsewhere does.
const server = (name: string, other: string) => `#!/usr/bin/env node
const http = require("node:http"), {execFileSync} = require("node:child_process"), path = require("node:path");
const [folder, , port] = process.argv.slice(2), example = process.env.PAPERBOAT_EXAMPLE || "";
const label = ${JSON.stringify(name[0].toUpperCase() + name.slice(1))};
http.createServer((q, r) => {
  if (q.method === "POST" && q.url === "/open") {
    try {
      const s = JSON.parse(execFileSync(process.env.PAPERBOAT_BIN, ["app", "open", ${JSON.stringify(other)}, folder, "--no-open", "--json"], {encoding: "utf8"}));
      r.setHeader("content-type", "application/json");
      return r.end(JSON.stringify({url: s.url.replace(/\\/?$/, "/") + "?open=fit.jl&morph=${other}"}));
    } catch (e) { r.statusCode = 502; return r.end(String(e)); }
  }
  r.setHeader("content-type", "text/html; charset=utf-8");
  r.end("<!doctype html><title>" + path.basename(folder) + " · " + label + "</title>" +
    "<p id=app>" + label + "</p><p id=folder>" + folder + "</p><p id=example>" + example + "</p>" +
    "<button id=go onclick=\\"fetch('/open', {method: 'POST'}).then((r) => r.json()).then((j) => location.assign(j.url))\\">fit.jl</button>");
}).listen(Number(port), "127.0.0.1");
`;

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(
    join(data, 'apps.toml'),
    ['malachite', 'julix']
      .map((n, i) => `[[apps]]\nname = "${n}"\nlabel = "${n[0].toUpperCase() + n.slice(1)}"\nlaunch = "bin/serve"\nport = ${27460 + i}\n`)
      .join(''),
  );
  for (const [name, other] of [
    ['malachite', 'julix'],
    ['julix', 'malachite'],
  ]) {
    const from = join(home, `${name}-src`);
    mkdirSync(join(from, 'bin'), {recursive: true});
    writeFileSync(join(from, 'bin/serve'), server(name, other));
    chmodSync(join(from, 'bin/serve'), 0o755);
    cli('app', 'install', name, '--from', from);
  }
  // an example hub where examples are found (a paperboat-examples checkout), which names the app it opens in
  mkdirSync(lab, {recursive: true});
  writeFileSync(join(examples, 'golden.py'), '');
  writeFileSync(join(lab, 'example.toml'), 'kind = "hub"\napp = "malachite"\nname = "Lab"\ndescription = "A study across the apps"\n');
  writeFileSync(join(lab, 'fit.jl'), 'k = 1\n');
});

test.afterAll(async () => {
  await closeLauncher(app);
  for (const a of ['malachite', 'julix'])
    try {
      cli('app', 'stop', a);
    } catch {}
  removeHome(home);
});

test('a morph inside an example hub: the other app opens on the example as the example, one window; Back returns', async () => {
  const opened = JSON.parse(cli('example', 'open', 'hubs/lab', '--no-open', '--json'));
  expect(opened.session.app).toBe('malachite');
  expect(opened.session.example).toBe('hubs/lab');
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : []), '--open', opened.url, '--title', 'Malachite'],
    env,
  });
  const w = await app.firstWindow();
  await expect(w).toHaveTitle('lab · Malachite');
  await expect(w.locator('#example')).toHaveText('hubs/lab');

  // a file of Julix's: the window morphs into Julix on the example's own folder
  await w.locator('#go').click();
  await expect(w).toHaveTitle('lab · Julix');
  expect(w.url()).toMatch(/\?open=fit\.jl&morph=julix$/);
  await expect(w.locator('#folder')).toHaveText(lab);
  // started as the example: read-only with its banner, never a plain folder ("Make it a hub" in Malachite)
  await expect(w.locator('#example')).toHaveText('hubs/lab');
  const julix = JSON.parse(cli('session', 'list', '--json')).find((s: {app: string}) => s.app === 'julix');
  expect(julix.project).toBe(lab);
  expect(julix.example).toBe('hubs/lab');
  expect(app.windows()).toHaveLength(1);

  // and back again, through the morph: Malachite on the example, as it was
  await w.goBack();
  await expect(w).toHaveTitle('lab · Malachite');
  await expect(w.locator('#example')).toHaveText('hubs/lab');
  expect(app.windows()).toHaveLength(1);
});
