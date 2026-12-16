import assert from 'node:assert/strict';
import {test} from 'node:test';
import {lateWords} from '../src/update.ts';

test('what the Apps page says when GitHub did not answer: the limit or no network, and when it asks again (#623)', () => {
  const retry = Date.UTC(2026, 11, 15, 12, 30) / 1000;
  assert.match(lateWords({reason: 'limit', retry}), /^GitHub limit reached, retrying at \d/);
  assert.match(lateWords({reason: 'offline', retry}), /^GitHub out of reach, retrying at \d/);
  assert.equal(lateWords(null), '');
  assert.equal(lateWords(undefined), '');
});
