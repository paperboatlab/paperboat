// The toast of a finished key says what was done, not what is being done ("Updating Julix" stayed on it, pb#625).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {doneTitle} from '../src/act.ts';

test('the verb of a key is said in the past once its command is done', () => {
  assert.equal(doneTitle('Updating Julix'), 'Updated Julix');
  assert.equal(doneTitle('Installing Julix from ~/work/julix'), 'Installed Julix from ~/work/julix');
  assert.equal(doneTitle('Updating 3 packages'), 'Updated 3 packages');
  assert.equal(doneTitle('Stopping every session'), 'Stopped every session');
  assert.equal(doneTitle('Running demo'), 'Ran demo');
});

test('a title with no known verb stays as it is', () => {
  assert.equal(doneTitle('Channel beta'), 'Channel beta');
  assert.equal(doneTitle('Saving'), 'Saved');
  assert.equal(doneTitle(''), '');
});
