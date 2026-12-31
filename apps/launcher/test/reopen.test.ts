import {test} from 'node:test';
import assert from 'node:assert/strict';
import {reopenWords} from '../electron/reopen.ts';

test('an app hands over its own install or update with --reopen, and nothing else is run', () => {
  for (const words of [
    ['app', 'update', 'julix', '--reopen'],
    ['app', 'install', 'julix@1.2.0', '--reopen', '--example', 'hubs/pendulum'],
    ['package', 'install', 'solver@2', '--reopen', '--hub', '/home/someone/lab'],
  ])
    assert.deepEqual(reopenWords(words), words);
  for (const words of [
    ['app', 'update', 'julix'],
    ['app', 'remove', 'julix', '--reopen'],
    ['package', 'remove', 'solver', '--reopen'],
    ['run', 'julix', '--reopen'],
    ['--reopen', 'app', 'update', 'julix'],
    ['app', 'update', 1, '--reopen'],
    'app update julix --reopen',
    undefined,
  ])
    assert.equal(reopenWords(words), null, JSON.stringify(words));
});
