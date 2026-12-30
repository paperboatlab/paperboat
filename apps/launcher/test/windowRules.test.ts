// The Launcher's windows are the kit's types (paperboat-ui's Dialog): none sets a size or a scroll of its own. How each
// is drawn at 960 by 600 is seen where the e2e specs have it open (e2e/windows.ts).
import assert from 'node:assert/strict';
import path from 'node:path';
import {test} from 'node:test';
import {windowRules} from '@paperboatlab/ui/window-rules';

test("no window of the Launcher's sets a size or a scroll of its own", () => {
  assert.deepEqual(windowRules(path.join(import.meta.dirname, '../src')), []);
});
