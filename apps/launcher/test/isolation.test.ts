// What the Runtimes page says of isolation (src/isolation.ts): nothing that what runs it doesn't do.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {containerChecks, isolationTag} from '../src/isolation.ts';

test('a native process is never drawn as sandboxed, whatever its app asked for', () => {
  for (const weakened of [undefined, [], ['writable project'], ['network', 'gpu']]) {
    assert.deepEqual(isolationTag({backend: 'native', weakened}), {text: 'no sandbox', title: 'Runs without a sandbox'});
  }
});

test("a container's lease says what its app asked for, and never that anyone approved it", () => {
  assert.deepEqual(isolationTag({backend: 'podman', weakened: []}), {text: 'sandboxed'});
  const more = isolationTag({backend: 'docker', weakened: ['network', 'writable project']});
  assert.equal(more.text, '+\u00a0network, writable project');
  assert.equal(more.title, 'More than the default: its app asked for it');
  assert.doesNotMatch(more.title!, /approv|you/i);
});

test("a container's checks: its engine's user mapping, and packages only where the runtime has them", () => {
  const words = (rootless: boolean, packages: boolean) => containerChecks(rootless, packages).map(c => c.join(' '));
  assert.ok(words(true, false).includes('Runs as you, not root rootless'));
  assert.ok(words(false, false).includes('Runs as you, not root --user')); // a rootful docker isn't "rootless"
  assert.ok(words(true, true).includes('Packages in their own volume')); // a line of its own, with no flag
  assert.ok(!words(true, false).some(w => /packages/i.test(w)));
  // what an app may ask for is said where it is checked
  for (const [text, flag] of containerChecks(true, false)) {
    if (flag === '--network=none' || flag === '/work/project:ro') assert.match(text, /unless an app asks/);
  }
});
