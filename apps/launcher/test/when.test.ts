// Times are this computer's (src/when.ts), not the UTC the CLI writes.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {age, localDay, localMinute} from '../src/when.ts';

process.env.TZ = 'Europe/Rome'; // one hour ahead of UTC in December

test("a UTC time is said by this computer's clock, its day too", () => {
  assert.equal(localMinute('2026-12-23T01:41:00Z'), '2026-12-23 02:41');
  assert.equal(localMinute('2026-12-22T23:30:12.345Z'), '2026-12-23 00:30');
  assert.equal(localDay('2026-12-22T23:30:00Z'), '2026-12-23');
});

test('a bare day, or no time at all, is left as it is', () => {
  assert.equal(localDay('2026-12-10'), '2026-12-10');
  assert.equal(localDay(''), '');
  assert.equal(localMinute('yesterday'), 'yesterday');
});

test('how long something has been up', () => {
  assert.equal(age(5), 'just now');
  assert.equal(age(12 * 60 + 30), '12 min');
  assert.equal(age(5400), '1 h 30 min');
});
