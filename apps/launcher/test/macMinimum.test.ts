// The Launcher and the CLI declare the same minimum macOS (pb#641): on 13 the Launcher started, but paperboat and
// paperboatd, built for 14.0, would not load.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {createRequire} from 'node:module';
import {test} from 'node:test';

const require = createRequire(import.meta.url);

test("the Launcher's minimum macOS is the CLI's deployment target", () => {
  const workflow = readFileSync(new URL('../../../.github/workflows/macos-packages.yml', import.meta.url), 'utf8');
  const targets = new Set([...workflow.matchAll(/CMAKE_OSX_DEPLOYMENT_TARGET[=:] ?"?(\d+(?:\.\d+)?)/g)].map(m => m[1]));
  assert.deepEqual([...targets], ['14.0']);
  assert.equal(require('../electron-builder.cjs').mac.minimumSystemVersion, [...targets][0]);
});
