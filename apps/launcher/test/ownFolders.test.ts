// No test runs with the person's own folders (scripts/own-folders.mts): a direct run is given folders of its own, every
// test that starts something imports it, and an environment made by hand starts from the test's folders. journeys/ runs
// releases in folders of its own and refuses the person's (journeys/owned.ts).
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {test} from 'node:test';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {folders, personal} from '../../../scripts/own-folders.mts';

const {homedir, uid} = os.userInfo();
const root = fileURLToPath(new URL('../../..', import.meta.url));
const own = path.join(root, 'scripts/own-folders.mts');
const all = ['apps/cli/test', 'apps/launcher/test', 'apps/launcher/e2e', 'apps/share/test', 'packages/client/test'].flatMap(under =>
  fs.readdirSync(path.join(root, under), {recursive: true, encoding: 'utf8'}).map(f => path.join(root, under, f)),
);
/** A person's own shell, as far as folders go. */
const theirs = {PATH: process.env.PATH, HOME: homedir, XDG_RUNTIME_DIR: `/run/user/${uid}`};

test("the person's folders are told from a test's own", () => {
  assert.deepEqual(personal(theirs), ['HOME', 'PAPERBOAT_HOME', 'PAPERBOAT_RUNTIME_DIR', 'XDG_RUNTIME_DIR']);
  const own = {...folders, XDG_RUNTIME_DIR: `/run/user/${uid}/pb-sandbox/0123`}; // scripts/sandbox.sh's
  assert.deepEqual(personal(own), []);
  const left = {
    XDG_CONFIG_HOME: path.join(homedir, '.config'),
    PAPERBOAT_LAUNCHER_SOCKET: `/run/user/${uid}/paperboat/launcher.sock`,
    PAPERBOAT_DATA_DIR: path.join(homedir, '.local/share/paperboat/data'),
  };
  assert.deepEqual(personal({...own, ...left}), Object.keys(left));
  assert.deepEqual(personal({...own, PAPERBOAT_BIN: path.join(homedir, '.local/share/paperboat/bin/paperboat')}), []);
  assert.deepEqual(personal({...own, PAPERBOAT_HOME: `/tmp/paperboat-${uid}`}), ['PAPERBOAT_HOME']);
});

test("a test run from a person's shell has folders of its own, and they go with it", () => {
  const module = JSON.stringify(pathToFileURL(own).href);
  // ones that run on: a paperboatd that a CLI starts, and the pause process podman keeps, which names no folder
  const leave = `const start = (name) => { const p = spawn(process.execPath, ["-e", "setTimeout(() => {}, 60000)", name], { detached: true, stdio: "ignore" }); p.unref(); return p; }; start(folders.HOME + "/left"); const tmp = folders.XDG_RUNTIME_DIR + "/libpod/tmp"; fs.mkdirSync(tmp, { recursive: true }); fs.writeFileSync(tmp + "/pause.pid", String(start("paused-${process.pid}").pid))`;
  const script = `import { spawn } from "node:child_process"; import fs from "node:fs"; import { folders, personal } from ${module}; ${leave}; console.log(JSON.stringify([folders, personal(process.env), process.env.PAPERBOAT_BACKENDS]))`;
  const env = {...theirs, XDG_CONFIG_HOME: path.join(homedir, '.config')};
  const out = execFileSync(process.execPath, ['--input-type=module', '-e', script], {env, encoding: 'utf8'});
  const [given, left, backends] = JSON.parse(out) as [Record<string, string>, string[], string];
  assert.deepEqual(left, []);
  assert.equal(backends, 'native'); // no containers in a throwaway folder
  for (const folder of Object.values(given)) {
    assert.match(folder, /^\/tmp\/pb-test-/);
    assert.ok(!fs.existsSync(folder), `${folder} is left behind`);
  }
  const running = execFileSync('ps', ['-axww', '-o', 'args='], {encoding: 'utf8'});
  assert.ok(!running.includes(`${given.HOME}/left`), 'what the test started still runs');
  assert.ok(!running.includes(`paused-${process.pid}`), 'the pause process still runs');
});

// what starts a server, a program or a browser, or holds a socket
const STARTS = /^(node:)?(child_process|net|http|https|http2|dgram)$|^(playwright|playwright-core|@playwright\/test)$/;
const IMPORT = /^[ \t]*(?:import|export)\b(?!\s+type\b)(?:[^"';]*?\bfrom)?\s*["']([^"'\n]+)["']|\bimport\(\s*["']([^"'\n]+)["']/gm;
const tests = all.filter(f => /\.(test|spec)\.(ts|tsx|mjs)$/.test(f));

/** Every file and package `file` runs, by its imports and theirs. */
function runs(file: string, seen = new Set<string>()): Set<string> {
  if (seen.has(file)) return seen;
  seen.add(file);
  // a package's name, or a module written inside a string
  if (!/\.(ts|tsx|mjs|js)$/.test(file) || !path.isAbsolute(file) || !fs.existsSync(file)) return seen;
  for (const [, plain, dynamic] of fs.readFileSync(file, 'utf8').matchAll(IMPORT)) {
    const spec = plain ?? dynamic;
    runs(spec.startsWith('.') ? path.resolve(path.dirname(file), spec) : spec, seen);
  }
  return seen;
}

test('every test that starts something imports own-folders.mts, itself or through what it imports', () => {
  const bare = tests.filter(file => {
    const all = runs(file);
    return !all.has(own) && [...all].some(m => STARTS.test(m));
  });
  assert.deepEqual(
    bare.map(f => path.relative(root, f)),
    [],
  );
});

// an `env` written out, with nothing spread into it, in a call that starts a program
const BY_HAND = /\b(spawn|exec|fork)\w*\([^;]*?\benv:\s*\{(?![^{}]*\.\.\.)/;

test("an environment made by hand starts from the test's own folders", () => {
  const byHand = all.filter(f => /\.(ts|tsx|mjs)$/.test(f) && BY_HAND.test(fs.readFileSync(f, 'utf8'))).map(f => path.relative(root, f));
  assert.deepEqual(byHand, [], 'start it with ...folders (scripts/own-folders.mts)');
});

test('the Python tests that start something have them too', {skip: process.platform === 'win32'}, () => {
  const python = path.join(root, 'tests/python');
  const bare = fs.readdirSync(python).filter(f => {
    const code = /^test_.*\.py$/.test(f) ? fs.readFileSync(path.join(python, f), 'utf8') : '';
    return /^(import|from) (subprocess|socket)\b/m.test(code) && !/^import own_folders\b/m.test(code);
  });
  assert.deepEqual(bare, [], 'import own_folders (tests/python/own_folders.py)');
  const script = `import json, os, own_folders; print(json.dumps([dict(os.environ), own_folders.personal(os.environ)]))`;
  const env = {...theirs, PYTHONDONTWRITEBYTECODE: '1'};
  const out = execFileSync('python3', ['-c', script], {cwd: python, env, encoding: 'utf8'});
  const [given, left] = JSON.parse(out) as [Record<string, string>, string[]];
  assert.deepEqual(left, []);
  for (const name of Object.keys(folders)) {
    assert.match(given[name], /^\/tmp\/pb-test-/);
    assert.ok(!fs.existsSync(given[name]), `${given[name]} is left behind`);
  }
});
