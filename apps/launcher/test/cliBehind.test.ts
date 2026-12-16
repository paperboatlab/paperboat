// A CLI older than the Launcher (src/update.ts cliBehind, #544): flagged by MAJOR.MINOR, never a checkout or a patch.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {cliBehind} from '../src/update.ts';

test('older by a minor or a major: flagged (the 0.2.0 beta under a 0.5.0 Launcher)', () => {
  assert.equal(cliBehind('0.2.0-beta.17', '0.5.0'), true);
  assert.equal(cliBehind('0.4.9', '0.5.0'), true);
  assert.equal(cliBehind('0.9.1', '1.0.0'), true);
});

test('equal, a patch behind, or newer: not flagged', () => {
  assert.equal(cliBehind('0.5.0', '0.5.0'), false);
  assert.equal(cliBehind('0.5.0', '0.5.3'), false);
  assert.equal(cliBehind('0.5.3', '0.5.0'), false);
  assert.equal(cliBehind('0.6.0', '0.5.0'), false);
  assert.equal(cliBehind('1.0.0', '0.9.1'), false);
});

test('a checkout (-dev) on either side is exempt', () => {
  assert.equal(cliBehind('0.2.0-dev', '0.5.0'), false);
  assert.equal(cliBehind('0.2.0', '0.5.0-dev'), false);
  assert.equal(cliBehind('0.9.1-dev', '0.9.1-dev'), false);
});

test('a version it cannot read is not flagged', () => {
  assert.equal(cliBehind('', '0.5.0'), false);
  assert.equal(cliBehind('nonsense', '0.5.0'), false);
});
