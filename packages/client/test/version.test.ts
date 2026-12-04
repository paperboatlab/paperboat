import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {test} from 'node:test';
import {fits, validRange} from '../src/version.ts';

// The shared table: the C++ fits() (paperboat/version.hpp) passes the same cases.
const table = JSON.parse(readFileSync(new URL('../../../tests/data/fits.json', import.meta.url), 'utf8')) as {
  cases: {version: string; range: string; fits: boolean; why: string}[];
};

test('fits: every case of the shared table', () => {
  assert.ok(table.cases.length > 20);
  for (const c of table.cases) assert.equal(fits(c.version, c.range), c.fits, `${c.version} in '${c.range}': ${c.why}`);
});

test('fits: no version or no range fits, as in the .pss check', () => {
  assert.ok(fits(undefined, '^1.0.0'));
  assert.ok(fits('1.0.0', undefined));
});

test('validRange: what fits() can read', () => {
  assert.ok(validRange('') && validRange('^0.3.1') && validRange('>=0.2.0, <0.5.0'));
  assert.ok(!validRange('latest') && !validRange('>=0.2.0,'));
});
