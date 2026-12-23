// The strip over a hub's File types says the same counts as File types (src/hubCounts.ts).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {counted} from '../src/hubCounts.ts';

test('the counts come from the file types; what only the hub counts stays', () => {
  const holds = {notes: 3, runs: 1, models: 1, files: 6, bytes: 4096};
  const types = {notes: 2, models: 1, runs: 2, media: 0, others: 1};
  assert.deepEqual(counted(holds, types), {notes: 2, runs: 2, models: 1, files: 6, bytes: 4096});
});
