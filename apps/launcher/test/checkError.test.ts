import assert from 'node:assert/strict';
import {test} from 'node:test';
import {checkError} from '../src/update.ts';

test("a failed check's toast says its title once: the error comes without the CLI's own opening (#687)", () => {
  assert.equal(checkError('could not check for updates: GitHub is out of reach'), 'GitHub is out of reach');
  assert.equal(checkError('paperboat: could not check for updates: its limit is used up'), 'its limit is used up');
  assert.equal(checkError('no answer'), 'no answer');
  assert.equal(checkError(undefined), '');
});
