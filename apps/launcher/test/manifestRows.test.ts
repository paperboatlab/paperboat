// An app, a package and a runtime that exist only as manifests, which no code of ours names: the search finds each by
// the words and the sentence in it. The real paperboat reads them ($PAPERBOAT_BIN, else <repo>/build/paperboat; skipped
// without one), and the kit's search looks through the rows made of its lists (@paperboat/client, rows.ts).
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {after, test} from 'node:test';
import {indexRows, searchRows} from '@paperboatlab/ui';
import {manifestRows} from '@paperboat/client/browser';

const bin = process.env.PAPERBOAT_BIN || path.join(import.meta.dirname, '../../../build/paperboat');
const skip = fs.existsSync(bin) ? false : `no paperboat build at ${bin}`;
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'pb-rows-'));
const home = path.join(tmp, 'home'),
  data = path.join(tmp, 'data'),
  lab = path.join(tmp, 'lab');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: path.join(tmp, 'run'),
  PAPERBOAT_DATA_DIR: data, // no app and no index but the test's
  PAPERBOAT_BACKENDS: 'native',
  PAPERBOAT_GITHUB_API: 'file:///nowhere',
};
const paperboat = (...args: string[]) => execFileSync(bin, args, {env, encoding: 'utf8', timeout: 30_000});
const list = (...args: string[]) => JSON.parse(paperboat(...args, '--json'));
const write = (file: string, text: string) => {
  fs.mkdirSync(path.dirname(file), {recursive: true});
  fs.writeFileSync(file, text);
};
after(() => {
  if (!skip) paperboat('daemon', 'stop');
  fs.rmSync(tmp, {recursive: true, force: true});
});

const COMMIT = '0123456789abcdef0123456789abcdef01234567';
const SOLID = `name = "solid"
label = "Solid"
description = "Solids from flat faces."
launch = "bin/serve"
port = 27260
alias = ["cad"]

[[actions]]
id = "extrude"
label = "Extrude…"
description = "Push a flat profile into a solid along a direction."
alias = ["pad", "pull", "thicken"]
on = ["face", "sketch"]
`;

test('an app, a package and a runtime that exist only as manifests are found by their words', {skip, timeout: 90_000}, () => {
  write(path.join(data, 'apps.toml'), '');
  write(path.join(data, 'indexes.toml'), '');
  write(path.join(lab, 'index.toml'), 'paperboat-index = 1\nname = "lab"\ndescription = "A test index"\n');
  const entry = (name: string, more: string, addon: string) =>
    write(
      path.join(lab, 'packages', name, '1.0.0.toml'),
      `paperboat-package = 1\n[package]\nname = "${name}"\nversion = "1.0.0"\n${more}\n[[addon]]\n${addon}\n`,
    );
  entry('solid', '', `kind = "app"\nname = "solid"\nsource = { url = "https://example.org/solid.tar.gz", sha256 = "${'a'.repeat(64)}" }`);
  write(path.join(lab, 'packages/solid/1.0.0/app.toml'), SOLID);
  entry(
    'estimators',
    'label = "Estimators"\ndescription = "The best estimate of a state from noisy measurements."\nalias = ["sensor fusion", "tracking"]',
    `kind = "toolkit"\nname = "kalman"\nsource = { git = "https://example.org/kalman.git", tag = "v1.0.0", commit = "${COMMIT}" }`,
  );
  write(
    path.join(home, 'runtimes/rust/runtime.toml'),
    'name = "rust"\nlabel = "Rust"\ndescription = "Rust code in notes and stations."\nalias = ["rs", "cargo"]\nversion = "1.0.0"\n' +
      'protocol = "paperboat-runtime/0"\nmodes = ["exec"]\n[native]\nrequires = "sh"\n',
  );
  paperboat('index', 'add', 'lab', lab);

  const rows = manifestRows({
    apps: list('app', 'list'),
    packages: list('package', 'search'),
    installed: list('package', 'list'),
    runtimes: list('runtime', 'list').runtimes,
  });
  const index = indexRows(rows.map(r => ({...r, name: r.label, group: r.kind, can: true})));
  const first = (typed: string) => searchRows(index, typed)[0]?.row.id;
  for (const [typed, id] of [
    ['cad', 'app:solid'],
    ['flat faces', 'app:solid'],
    ['pad', 'solid.extrude'],
    ['thicken', 'solid.extrude'],
    ['sensor fusion', 'package:estimators'],
    ['noisy measurements', 'package:estimators'],
    ['cargo', 'runtime:rust'],
    ['rust', 'runtime:rust'],
  ])
    assert.equal(first(typed), id, typed);
  // and with a face picked, what is made for it is known
  assert.deepEqual(
    rows.filter(r => r.on?.includes('face')).map(r => r.label),
    ['Extrude…'],
  );
  assert.ok(rows.every(r => r.installed === (r.kind === 'runtime')));
});
