// What keeps a second share from writing a hub's people: it lies with them, so it holds whatever a process takes for its
// runtime folder, and it is let go with its process.
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {mkdirSync, mkdtempSync, readdirSync, rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {SharedAlready} from '@paperboatlab/collab/share';
import {hold} from '../src/lock.ts';

test('one process holds a folder, however long its path, until it lets go or is gone', {timeout: 30_000}, async t => {
  const dir = mkdtempSync(join(tmpdir(), 'held-'));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  // far over the 104 to 108 bytes that a socket's path may have
  const folder = join(dir, 'h'.repeat(80), 'i'.repeat(80), 'shared', 'h_furuta');
  mkdirSync(folder, {recursive: true});
  const first = await hold('h_furuta', folder);
  await assert.rejects(hold('h_furuta', folder), SharedAlready);
  first.close();
  assert.deepEqual(readdirSync(join(folder, 'shares')), []);
  // another process: killed, it leaves the folder free
  const lock = new URL('../src/lock.ts', import.meta.url).href;
  const script = `const {hold} = await import(${JSON.stringify(lock)});
await hold('h_furuta', ${JSON.stringify(folder)});
console.log('held');
setInterval(() => {}, 1000);`;
  const other = spawn(process.execPath, ['--input-type=module', '-e', script], {cwd: join(import.meta.dirname, '..')});
  t.after(() => void other.kill('SIGKILL'));
  await once(other.stdout, 'data');
  await assert.rejects(hold('h_furuta', folder), SharedAlready);
  other.kill('SIGKILL');
  await once(other, 'exit');
  const third = await hold('h_furuta', folder);
  third.close();
});
