// When an open Launcher looks for a newer Paperboat by itself (src/update.ts lookDue, paperboat#1212).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {CHECK_EVERY_MS, LOOK_EVERY_MS, lookDue} from '../src/update.ts';

const at = Date.parse('2026-12-30T00:00:00Z');
const answered = {tried: at, answered: at};

test('brought to the front, it looks again after ten minutes, not before', () => {
  assert.equal(lookDue(at + LOOK_EVERY_MS - 1, answered, true), false);
  assert.equal(lookDue(at + LOOK_EVERY_MS, answered, true), true);
});

test('left alone, once the last answer is six hours old by the clock, however long it slept', () => {
  assert.equal(lookDue(at + CHECK_EVERY_MS - 1, answered, false), false);
  assert.equal(lookDue(at + CHECK_EVERY_MS, answered, false), true);
  assert.equal(lookDue(at + 3 * CHECK_EVERY_MS, answered, false), true);
});

test('a check that did not answer is made again after ten minutes, not six hours later', () => {
  const failed = {tried: at + CHECK_EVERY_MS, answered: at};
  assert.equal(lookDue(failed.tried + LOOK_EVERY_MS - 1, failed, false), false);
  assert.equal(lookDue(failed.tried + LOOK_EVERY_MS, failed, false), true);
});

test('before the first check, which comes shortly after the start, nothing else asks', () => {
  assert.equal(lookDue(at, {tried: 0, answered: 0}, true), false);
  assert.equal(lookDue(at, {tried: 0, answered: 0}, false), false);
});
