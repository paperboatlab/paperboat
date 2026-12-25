// The folder an app's page names for the folder dialog to open in (electron/startFolder.ts).
import assert from 'node:assert/strict';
import {mkdirSync, mkdtempSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join, relative} from 'node:path';
import {test} from 'node:test';
import {startFolder} from '../electron/startFolder.ts';

test('the dialog opens in the folder the page names; one that is gone, a file or half a path is the system’s', async () => {
  const dir = mkdtempSync(join(tmpdir(), 'start-folder-')),
    sites = join(dir, 'Sites'),
    file = join(dir, 'notes.md');
  try {
    mkdirSync(sites);
    writeFileSync(file, '');
    assert.equal(await startFolder(sites), sites);
    for (const none of [join(dir, 'gone'), file, relative(process.cwd(), sites), '', undefined, null, 7, [sites]])
      assert.equal(await startFolder(none), undefined, String(none));
  } finally {
    rmSync(dir, {recursive: true, force: true});
  }
});
