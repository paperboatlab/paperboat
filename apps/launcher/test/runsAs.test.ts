// What the Runtimes page's row says runs (src/runsAs.ts): the version that runs, not the one the runtime pins.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import type {Runtime} from '@paperboat/client/browser';
import {backendWords, modeWords, needs, runsAs, runsOn, runtimeTag} from '../src/runsAs.ts';

const python = (backends: Runtime['backends']): Runtime => ({
  name: 'python',
  label: 'Python',
  version: '3.12',
  modes: ['session'],
  backends,
});
const no = {usable: false, ready: false};

test("natively, the host's interpreter's version (QA on a Mac: 3.9.6, not 3.12 · ready)", () => {
  assert.equal(
    runsAs(python({podman: no, docker: no, native: {usable: true, ready: true, version: '3.9.6'}})),
    "uses this computer's Python 3.9",
  );
  assert.equal(runsAs(python({native: {usable: true, ready: true}})), "uses this computer's Python"); // paperboatd couldn't read it
});

test("an image that is ready runs the runtime's own version", () => {
  const native = {usable: true, ready: true, version: '3.9.6'};
  assert.equal(runsAs(python({podman: {usable: true, ready: true}, native})), '3.12 · ready');
});

test("nothing ready: not downloaded, or it can't run here", () => {
  assert.equal(runsAs(python({podman: {usable: true, ready: false}, native: {usable: true, ready: false}})), '3.12 · not downloaded');
  assert.equal(runsAs(python({podman: no, native: no})), "3.12 · can't run here");
});

test("on a Mac a container doesn't run sessions: never 'ready' for it (paperboat#1)", () => {
  const podman = {usable: true, ready: true, sessions: false};
  assert.equal(
    runsAs(python({podman, native: {usable: true, ready: true, sessions: true, version: '3.9.6'}})),
    "uses this computer's Python 3.9",
  );
  assert.equal(runsAs(python({podman, native: {usable: true, ready: false, sessions: true}})), "3.12 · can't run here");
});

test('an app card says what runs each runtime, as the Runtimes page does', () => {
  const list = [python({native: {usable: true, ready: true, version: '3.9.6'}})];
  assert.equal(runtimeTag('python@3.12', list), "this computer's Python 3.9");
  assert.equal(runtimeTag('python@3.12', list, undefined, true), "Python 3.9 on the hub's server");
  assert.equal(runsAs(list[0]!, undefined, true), "uses Python 3.9 on the hub's server");
  assert.equal(runtimeTag('julia@1.11', list), 'julia 1.11'); // paperboatd hasn't said: as the app pins it
  assert.equal(runtimeTag('python@3.12'), 'python 3.12');
});

// paperboatd takes the first engine that can run it, its machine started if stopped, before native (paperboat#715)
test("podman's machine stopped: it runs there, not natively, and says it starts the machine", () => {
  const native = {usable: true, ready: true, sessions: true, version: '3.9.6'};
  assert.equal(
    runsAs(python({podman: {usable: true, ready: false, sessions: true, starts_machine: true}, docker: no, native})),
    '3.12 · starts its machine',
  );
  assert.equal(
    runtimeTag('python@3.12', [python({podman: {usable: true, ready: false, starts_machine: true}, native})]),
    'python 3.12 · starts its machine',
  );
});

test("an image not pulled yet with the host's program there: a lease pulls it, so not native", () => {
  const native = {usable: true, ready: true, version: '3.9.6'};
  assert.equal(runsAs(python({podman: {usable: true, ready: false}, native})), '3.12 · not downloaded');
});

// paperboatd walks its backend order (runtimes.list's `order`), not engines first (the Launcher's e2e on Linux)
test('PAPERBOAT_BACKENDS=native: native runs it, whatever engines are here', () => {
  const backends = {
    podman: {usable: true, ready: false},
    docker: {usable: true, ready: true},
    native: {usable: true, ready: true, version: '1.0'},
  };
  assert.equal(runsAs(python(backends), ['native']), "uses this computer's Python 1.0");
  assert.equal(runtimeTag('python@3.12', [python(backends)], ['native']), "this computer's Python 1.0");
  assert.equal(runsAs(python({podman: {usable: true, ready: true}, native: no}), ['native']), "3.12 · can't run here");
});

test('native before podman: native when the host has the program, else podman', () => {
  const podman = {usable: true, ready: false, starts_machine: true};
  assert.equal(
    runsAs(python({podman, native: {usable: true, ready: true, version: '3.9.6'}}), ['native', 'podman']),
    "uses this computer's Python 3.9",
  );
  assert.equal(runsAs(python({podman, native: no}), ['native', 'podman']), '3.12 · starts its machine');
});

test('what runs it, by name: the Isolation card draws a container only for a container', () => {
  const native = {usable: true, ready: true};
  assert.equal(runsOn(python({podman: {usable: true, ready: false}, native})), 'podman'); // pulled by the lease
  assert.equal(runsOn(python({podman: no, docker: {usable: true, ready: true}, native})), 'docker');
  assert.equal(runsOn(python({podman: no, docker: no, native})), 'native');
  assert.equal(runsOn(python({podman: no, native: {usable: true, ready: false}})), undefined);
});

test("a runtime that can't run here says what it lacks, on this computer or the hub's server", () => {
  const r = python({podman: no, native: no});
  assert.equal(needs(r), 'Needs Podman or Docker, or Python on this computer');
  assert.equal(needs(r, true), "Needs Podman or Docker, or Python on the hub's server");
  assert.equal(needs(python({podman: no})), 'Needs Podman or Docker');
});

test("where runtimes run, in words, with the CLI's terms as hints", () => {
  const native = {
    name: 'native',
    available: true,
    rootless: false,
    selinux: false,
    detail: 'processes on this host (read-only projects: Landlock)',
  };
  assert.deepEqual(backendWords(native), {
    name: 'this computer',
    hint: 'native: your own programs, no sandbox',
    detail: "your computer's programs, no sandbox",
    more: 'Read-only folders are held by Landlock',
  });
  assert.deepEqual(backendWords(native, true), {
    name: "the hub's server",
    hint: "native: the server's own programs, no sandbox",
    detail: 'its programs, no sandbox',
    more: 'Read-only folders are held by Landlock',
  });
  const podman = {name: 'podman', available: true, rootless: true, selinux: true, detail: 'podman 5.6.1'};
  assert.deepEqual(backendWords(podman), {name: 'podman', hint: undefined, detail: '5.6.1 · runs as you', more: 'rootless, SELinux on'});
  assert.equal(backendWords(podman, true).detail, '5.6.1 · not as root');
  assert.equal(backendWords({...podman, name: 'docker', rootless: false, detail: 'docker 28.1.1'}).detail, '28.1.1');
  assert.deepEqual(backendWords({...podman, available: false, installed: true, reason: 'the machine is stopped'}), {
    name: 'podman',
    hint: undefined,
    detail: 'installed, not running',
    more: 'the machine is stopped',
  });
});

test('how a runtime is used, as people say it', () => {
  assert.equal(modeWords(['session', 'station', 'exec']), 'sessions · stations · commands');
});
