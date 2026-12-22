import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {existsSync, mkdirSync, mkdtempSync, readdirSync, rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {basename, dirname, join} from 'node:path';
import test from 'node:test';
import {makeShareHome} from '../src/share-home.ts';

test('a share keeps its runs in a folder of its own, and the next one removes what a crash left', async t => {
  const home = mkdtempSync(join(tmpdir(), 'share-home-'));
  t.after(() => rmSync(home, {recursive: true, force: true}));
  const shares = join(home, 'cache', 'shares');
  const gone = spawnSync(process.execPath, ['-e', '']).pid; // a process that has ended
  const crashed = join(shares, gone + '-crashed');
  mkdirSync(join(crashed, 'cache', 'simplicial', 'runs'), {recursive: true});
  // another share still running (this process stands for it), and a folder that is no share's
  const running = join(shares, process.pid + '-running');
  mkdirSync(running);
  mkdirSync(join(shares, 'other'));

  const own = await makeShareHome(home);
  assert.equal(dirname(own), shares);
  assert.match(basename(own), new RegExp('^' + process.pid + '-'));
  assert.equal(existsSync(crashed), false);
  assert.deepEqual(readdirSync(shares).sort(), [basename(own), basename(running), 'other'].sort());
});
