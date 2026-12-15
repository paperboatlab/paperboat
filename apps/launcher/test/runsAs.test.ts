// What the Runtimes page's row says runs (src/runsAs.ts): the version that runs, not the one the runtime pins.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import type {Runtime} from '@paperboat/client/browser';
import {runsAs} from '../src/runsAs.ts';

const python = (backends: Runtime['backends']): Runtime => ({name: 'python', version: '3.12', modes: ['session'], backends});
const no = {usable: false, ready: false};

test("natively, the host's interpreter's version (QA on a Mac: 3.9.6, not 3.12 · ready)", () => {
  assert.equal(runsAs(python({podman: no, docker: no, native: {usable: true, ready: true, version: '3.9.6'}})), '3.9.6 · native');
  assert.equal(runsAs(python({native: {usable: true, ready: true}})), 'native'); // paperboatd couldn't read it
});

test("an image that is ready runs the runtime's own version", () => {
  const native = {usable: true, ready: true, version: '3.9.6'};
  assert.equal(runsAs(python({podman: {usable: true, ready: true}, native})), '3.12 · ready');
});

test('nothing ready: not pulled, or no backend', () => {
  assert.equal(runsAs(python({podman: {usable: true, ready: false}, native: {usable: true, ready: false}})), '3.12 · not pulled');
  assert.equal(runsAs(python({podman: no, native: no})), '3.12 · no backend');
});
