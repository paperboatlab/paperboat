import assert from 'node:assert/strict';
import {test} from 'node:test';
import {availableEmpty, indexFoot, indexInUse, indexSentence, updateFailed, type IndexRow} from '../src/indexes.ts';

const now = Date.parse('2026-12-15T12:00:00Z');
const ok: IndexRow = {name: 'paperboatlab', packages: 12, error: '', state: 'ok', fetched: '2026-12-15T11:00:00Z'};

test('one package is "1 package", and Update index fails in the page\'s words, not git\'s (#687)', () => {
  assert.equal(indexFoot({...ok, packages: 1}, now), 'paperboatlab · 1 package');
  const git = "paperboat: could not fetch https://x: fatal: unable to access 'https://x/': Could not resolve host";
  assert.equal(updateFailed(git, [{...ok, state: 'offline'}], now), "Offline: paperboatlab's index is shown from the copy read 1 h ago.");
  assert.equal(updateFailed('reading…\npaperboat: no index is added', [ok], now), 'no index is added');
});

test('an index offline, in use, unreachable or unreadable is said in plain words, never as git said it (#372)', () => {
  const offline: IndexRow = {...ok, state: 'offline'};
  assert.equal(indexFoot(ok, now), 'paperboatlab · 12 packages');
  assert.equal(indexFoot(offline, now), 'paperboatlab · offline, the copy read 1 h ago');
  assert.match(indexSentence([offline], now), /^Offline: paperboatlab's index is shown from the copy read 1 h ago\.$/);
  assert.equal(indexFoot({...ok, state: 'in use'}, now), 'paperboatlab · in use by another command, the copy read 1 h ago');
  const cold: IndexRow = {
    name: 'paperboatlab',
    packages: null,
    error:
      "index paperboatlab can't be reached, and no copy of it is here: could not fetch https://x: fatal: unable to access 'https://x/': Could not resolve host",
    state: 'unreachable',
    fetched: null,
  };
  assert.equal(indexFoot(cold, now), "paperboatlab · can't be reached");
  for (const words of [indexSentence([cold], now), availableEmpty([cold], '', false, now)]) {
    assert.match(words, /^Couldn't reach paperboatlab's index/);
    assert.doesNotMatch(words, /fatal|unable to access|git/);
  }
  assert.equal(indexSentence([ok], now), '');
});

test('Available says it is reading while it reads, and "no packages" only after', () => {
  assert.equal(availableEmpty([], '', true), 'Reading the indexes…');
  assert.equal(availableEmpty([], '', false), 'The indexes have no packages.');
  assert.equal(availableEmpty([ok], 'lqr', false), 'No package has "lqr".');
});

test('Update index while another command has the index is a note, not a failure (#370)', () => {
  assert.equal(indexInUse('index paperboatlab is in use by another command: using the copy from 2026-12-15T11:00:00Z'), true);
  assert.equal(indexInUse('index x is being fetched by another command: using the copy from y'), true);
  assert.equal(indexInUse("index x can't be reached, and no copy of it is here"), false);
});
