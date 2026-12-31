import '../../../scripts/own-folders.mts';
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {engineStatuses, type Job} from '../src/index.ts';

const ev = (event: string, rest: Record<string, unknown> = {}) => ({event, engine: 'podman', machine: 'm', ...rest});
const be = (reason: string, rest = {}) => ({
  name: 'podman',
  available: false,
  installed: true,
  detail: '',
  rootless: true,
  selinux: false,
  reason,
  ...rest,
});

test("starting, then started: nothing; a failed start keeps the engine's words", () => {
  assert.deepEqual(engineStatuses([ev('engine.starting')]), [{kind: 'starting', engine: 'podman', machine: 'm'}]);
  assert.deepEqual(engineStatuses([ev('engine.starting'), ev('engine.started')]), []);
  assert.deepEqual(engineStatuses([ev('engine.starting'), ev('engine.start_failed', {error: 'not enough memory'})]), [
    {kind: 'failed', engine: 'podman', machine: 'm', error: 'not enough memory'},
  ]);
});

test('a missing machine is offered until it is made', () => {
  const missing = ev('engine.machine_missing', {download: '936 MB', disk: '11 GB', command: 'paperboat runtime machine init'});
  assert.equal(engineStatuses([missing])[0].kind, 'missing');
  assert.deepEqual(engineStatuses([missing, ev('engine.machine_made')]), []);
});

test('a backend that says so shows from the start, and an event since says otherwise', () => {
  const reason = 'podman has no machine yet: run `paperboat runtime machine init` (it downloads 936 MB and takes 11 GB of disk)';
  assert.deepEqual(engineStatuses([], [be(reason)]), [
    {kind: 'missing', engine: 'podman', download: '936 MB', disk: '11 GB', command: 'paperboat runtime machine init'},
  ]);
  assert.deepEqual(engineStatuses([ev('engine.machine_made')], [be(reason)]), []);
  assert.deepEqual(engineStatuses([], [be("podman's machine podman-machine-default didn't start: no memory")]), [
    {kind: 'failed', engine: 'podman', machine: 'podman-machine-default', error: 'no memory'},
  ]);
  assert.deepEqual(engineStatuses([], [be('', {available: true})]), []);
  assert.deepEqual(engineStatuses([], [be('podman is installed but not running', {})]), []);
});

test("the machine being made shows the CLI's latest line", () => {
  const job = {
    id: 1,
    line: 'runtime machine init',
    command: 'runtime machine init',
    state: 'running',
    output: ['Looking up the image', 'Copying blob 2 of 9', ''],
    started: 0,
  } as Job;
  assert.deepEqual(engineStatuses([ev('engine.machine_missing')], [], [job]), [
    {kind: 'making', engine: 'podman', line: 'Copying blob 2 of 9'},
  ]);
  assert.deepEqual(engineStatuses([], [], [{...job, state: 'done'}]), []);
});

test('a backend that is available now clears a failed or missing state, never a machine starting or being made', () => {
  const up = be('', {available: true});
  // podman started by hand after its machine failed to start; the machine made elsewhere after it was offered
  assert.deepEqual(engineStatuses([ev('engine.start_failed', {error: 'no memory'})], [up]), []);
  assert.deepEqual(engineStatuses([ev('engine.machine_missing')], [up]), []);
  // still down: the failure and the offer stay
  assert.equal(engineStatuses([ev('engine.start_failed', {error: 'no memory'})], [be('machine failed')])[0].kind, 'failed');
  assert.equal(engineStatuses([ev('engine.machine_missing')], [be('podman has no machine yet')])[0].kind, 'missing');
  // another engine's backend is no answer for this one
  assert.equal(engineStatuses([ev('engine.start_failed', {error: 'x'})], [{...up, name: 'docker'}])[0].kind, 'failed');
  // starting stays shown: its backend isn't up until the start ends
  assert.deepEqual(engineStatuses([ev('engine.starting')], [up]), [{kind: 'starting', engine: 'podman', machine: 'm'}]);
  // being made stays shown, though the backend answers meanwhile
  const job = {
    id: 1,
    line: 'runtime machine init',
    command: 'runtime machine init',
    state: 'running',
    output: ['Copying'],
    started: 0,
  } as Job;
  assert.deepEqual(engineStatuses([ev('engine.machine_missing')], [up], [job]), [{kind: 'making', engine: 'podman', line: 'Copying'}]);
});
