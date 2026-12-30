// The Console's lines put together as entries, and how the client follows them.

import assert from 'node:assert/strict';
import {test} from 'node:test';
import {CONSOLE_FLUSH_MS, createClient, WATCH_RETRY_MS, type Job} from '../src/client.ts';
import {CONSOLE_LINES, consoleEntries, plainText, takeLines, type ConsoleLine} from '../src/console.ts';
import {fakeTransport} from '../src/fake.ts';

let seq = 0;
const line = (run: string, kind: ConsoleLine['kind'], text: string, more: Partial<ConsoleLine> = {}): ConsoleLine => ({
  seq: ++seq,
  at: 1000 + seq,
  run,
  from: 'terminal',
  kind,
  text,
  stream: 1,
  ...more,
});
const job = (tag: string, more: Partial<Job> = {}): Job => ({
  id: 1,
  line: 'app list',
  command: 'app.list',
  state: 'done',
  output: [],
  started: 1,
  tag,
  ...more,
});

test('takeLines: a number heard again takes its line’s place, and only the newest 500 stay', () => {
  const first = line('a', 'progress', '4 MB');
  const lines = takeLines([line('a', 'cmd', 'app install x'), first], [{...first, text: '8 MB'}]);
  assert.deepEqual(
    lines.map(l => l.text),
    ['app install x', '8 MB'],
  );
  const flood = Array.from({length: CONSOLE_LINES + 100}, (_, i) => line('b', 'out', `${i}`));
  const kept = takeLines(lines, flood);
  assert.equal(kept.length, CONSOLE_LINES);
  assert.equal(kept.at(-1)!.text, `${CONSOLE_LINES + 99}`);
  assert.equal(kept[0].text, '100');
});

test('consoleEntries: one a command, with who started it and how it ended', () => {
  const entries = consoleEntries(
    [
      line('a', 'cmd', 'package install toolkit-for-arduino', {from: 'launcher'}),
      line('b', 'cmd', 'runtime ps', {from: 'tui:julix'}),
      line('a', 'out', 'reading the index', {from: 'launcher'}),
      line('b', 'out', 'omc  idle', {from: 'tui:julix'}),
      line('a', 'ok', '', {
        from: 'launcher',
        change: {
          added: [{kind: 'toolkit', name: 'arduino', version: '0.1.0', owners: ['toolkit-for-arduino']}],
          removed: [],
          packages: [{name: 'toolkit-for-arduino', version: '0.1.0', was: '', label: 'Toolkit for Arduino'}],
          hub: {name: 'Lab', listed: true, state: 'added'},
        },
      }),
      line('b', 'ok', '', {from: 'tui:julix'}),
      line('c', 'cmd', 'station pack pendulum', {from: 'simplicial'}),
      line('c', 'out', 'packing', {from: 'simplicial'}),
      line('c', 'failed', 'no C++ compiler found', {from: 'simplicial'}),
      line('d', 'cmd', 'runtime pull julia'),
      line('d', 'progress', '38 of 57 MB'),
    ],
    [],
    {stream: 1},
  );
  assert.deepEqual(
    entries.map(e => [e.who, e.command, e.running]),
    [
      ['launcher', 'package install toolkit-for-arduino', false],
      ['terminal', 'runtime ps', false],
      ['simplicial', 'station pack pendulum', false],
      ['terminal', 'runtime pull julia', true],
    ],
  );
  const [installed, listed, failed, pulling] = entries;
  assert.equal(installed.end!.failed, false);
  assert.equal(installed.end!.text, 'Toolkit for Arduino 0.1.0 installed · added to Lab'); // by its label, as the bell
  assert.deepEqual(
    installed.output.map(l => l.text),
    ['reading the index'],
  );
  // no news of its own: its last line says how it went
  assert.deepEqual([listed.end, listed.output], [{failed: false, text: 'omc  idle'}, []]);
  assert.deepEqual(failed.end, {failed: true, text: 'no C++ compiler found'});
  assert.deepEqual([pulling.end, pulling.output[0].progress], [undefined, true]);
});

test('consoleEntries: a refused package says which and why; a command cut off says it stopped', () => {
  const [refused, stopped, quiet] = consoleEntries(
    [
      line('a', 'cmd', 'package install nothing'),
      line('a', 'failed', 'no package nothing', {
        change: {package: 'nothing', why: 'no package nothing', command: 'package install', from: 'terminal'},
      }),
      line('b', 'cmd', 'app install julix'),
      line('b', 'failed', ''),
      line('c', 'cmd', 'runtime stop x'),
      line('c', 'ok', ''),
    ],
    [],
    {stream: 1},
  );
  assert.deepEqual(refused.end, {failed: true, text: "nothing can't be installed · no package nothing"});
  assert.deepEqual(refused.output, []); // one line of why is the sentence's own
  assert.deepEqual(stopped.end, {failed: true, text: 'stopped'});
  assert.deepEqual(quiet.end, {failed: false, text: 'done'});

  // of several lines the sentence has one: all of them stand above it
  const why =
    "rig can't be installed; nothing was changed:\nTheir versions conflict.\nThe conflict is caused by:\n    rig 1.0 needs numerics 2\n";
  const [conflict] = consoleEntries(
    [
      line('d', 'cmd', 'package install rig'),
      line('d', 'out', 'checking…'),
      line('d', 'failed', '', {change: {package: 'rig', why, command: 'package install', from: 'terminal'}}),
    ],
    [],
    {stream: 1},
  );
  assert.deepEqual(
    conflict.output.map(l => l.text),
    [
      'checking…',
      "rig can't be installed; nothing was changed:",
      'Their versions conflict.',
      'The conflict is caused by:',
      '    rig 1.0 needs numerics 2',
    ],
  );
  assert.equal(conflict.end!.text, "rig can't be installed · Their versions conflict.");
});

test('consoleEntries: what was typed here is “you”, is told once, and shows where paperboatd tells nothing', () => {
  const typed = job('you-1', {line: 'app install julix', state: 'running', output: ['cloning'], started: 2000});
  const list = job('you-2', {result: 'julix  0.14.2\n', started: 2001});
  const unknown = job('you-3', {line: 'julix run', state: 'failed', error: 'no command ‘julix’', app: 'julix', started: 2002});
  // before paperboatd says anything, and with one from before that never does
  let entries = consoleEntries([], [typed, list, unknown]);
  assert.deepEqual(
    entries.map(e => [e.key, e.who, e.command, e.running, e.output.map(l => l.text), e.end, e.app]),
    [
      ['you-1', 'you', 'app install julix', true, ['cloning'], undefined, undefined],
      ['you-2', 'you', 'app list', false, ['julix  0.14.2'], undefined, undefined],
      ['you-3', 'you', 'julix run', false, [], {failed: true, text: 'no command ‘julix’'}, 'julix'],
    ],
  );
  // told: the run takes the job's place, under the same key, not beside it
  const run = [line('r', 'cmd', 'app install julix', {of: 'you-1', from: 'launcher', at: 2000})];
  entries = consoleEntries(run, [typed, list], {stream: 1});
  assert.deepEqual(
    entries.map(e => [e.key, e.who, e.running]),
    [
      ['you-1', 'you', true],
      ['you-2', 'you', false],
    ],
  );
  // a tag that isn't the Console's says nothing of who
  assert.equal(consoleEntries([line('s', 'cmd', 'x', {of: 'job-7', from: 'julix'})], [], {stream: 1})[0].who, 'julix');
});

test('consoleEntries: what a typed command printed that paperboatd keeps none of shows all the same', () => {
  const run = [line('r', 'cmd', 'run 02-cart-pole', {of: 'you-1'}), line('r', 'ok', '', {of: 'you-1'})];
  const [e] = consoleEntries(run, [job('you-1', {line: 'run 02-cart-pole', result: 'stations got: run 02-cart-pole\n'})], {stream: 1});
  assert.deepEqual([e.output.map(l => l.text), e.end], [['stations got: run 02-cart-pole'], {failed: false, text: 'done'}]);
  // what paperboatd has of it is not said again
  const said = [line('s', 'cmd', 'app install x', {of: 'you-2'}), line('s', 'out', 'cloning', {of: 'you-2'})];
  const [f] = consoleEntries(said, [job('you-2', {result: 'cloning'})], {stream: 1});
  assert.deepEqual(
    f.output.map(l => l.text),
    ['cloning'],
  );
});

test('plainText: a program’s colours and control characters go, its words, lines and tabs stay', () => {
  assert.equal(
    plainText('\x1b[90m127.0.0.1\x1b[0m "GET \x1b[36m/\x1b[0m" \x1b[1;38;5;32m200\x1b[m\n\tat line 2\n'),
    '127.0.0.1 "GET /" 200\n\tat line 2\n',
  );
  // a window title, a link, a charset, a bell
  assert.equal(plainText('\x1b]0;title\x07a \x1b]8;;http://x\x1b\\link\x1b]8;;\x1b\\ \x1b(Bb\x07'), 'a link b');
  // rewritten with \r: the last state; a Windows line end is one
  assert.equal(plainText('10%\r55%\r\x1b[2K100%\r\nnext\r\n'), '100%\nnext\n');
});

test('consoleEntries: what a typed command printed reads without its colours, while it runs and after', () => {
  const red = '\x1b[31mno\x1b[0m';
  const said = (more: Partial<Job>) => consoleEntries([], [job('you-1', {line: 'run x', ...more})])[0];
  assert.equal(said({state: 'running', output: [red]}).output[0].text, 'no');
  assert.equal(said({result: `${red}\n`}).output[0].text, 'no');
  assert.equal(said({state: 'failed', error: red}).end?.text, 'no');
  // the same where paperboatd told of the run and has none of its printing
  const run = [line('r', 'cmd', 'run x', {of: 'you-1'})];
  assert.equal(consoleEntries(run, [job('you-1', {result: red})])[0].output[0].text, 'no');
  assert.equal(consoleEntries(run, [job('you-1', {state: 'failed', error: red})])[0].end?.text, 'no');
});

test('consoleEntries: cleared, nothing of before shows; a run heard only on an earlier following waits for no end', () => {
  const lines = [line('a', 'cmd', 'app list', {at: 10}), line('b', 'cmd', 'runtime pull julia', {at: 30})];
  assert.deepEqual(
    consoleEntries(lines, [job('you-1', {started: 15}), job('you-2', {started: 40})], {since: 20, stream: 1}).map(e => e.key),
    ['b', 'you-2'],
  );
  assert.equal(consoleEntries(lines, [], {stream: 3})[1].running, false);
});

test('followConsole: lines only, gathered, followed again when the stream ends; cleared', t => {
  t.mock.timers.enable({apis: ['setTimeout', 'Date']});
  const tr = fakeTransport({});
  const c = createClient(tr);
  const stop = c.followConsole();
  tr.emit({event: 'runtime.state'}); // a paperboatd from before keeps no lines and sends its events
  tr.emit({event: 'console.line', ...line('a', 'cmd', 'app list'), stream: undefined});
  assert.equal(c.getState().console.length, 0);
  t.mock.timers.tick(CONSOLE_FLUSH_MS);
  assert.deepEqual(
    c.getState().console.map(l => [l.text, l.stream]),
    [['app list', c.getState().consoleStream]],
  );

  const first = c.getState().consoleStream;
  tr.endStreams();
  return Promise.resolve().then(() => {
    assert.ok(c.getState().consoleStream > first, 'what was running is heard of no more');
    t.mock.timers.tick(WATCH_RETRY_MS);
    assert.equal(tr.streams(), 1);
    t.mock.timers.tick(5000);
    c.clearConsole();
    assert.equal(c.getState().consoleCleared, Date.now());
    stop();
    assert.equal(tr.streams(), 0);
  });
});

test('run: the tag goes to the CLI and stays on the job', async () => {
  const tr = fakeTransport({help: []});
  const tags: [string, string][] = [];
  const c = createClient({
    ...tr,
    call: (argv, onLine, json, signal, run) => (run && tags.push([argv.join(' '), run]), tr.call(argv, onLine, json, signal)),
  });
  const j = await c.run('help', {text: true, tag: 'you-9'});
  // the lists read again as it ends carry none
  assert.deepEqual([tags, j.tag], [[['help', 'you-9']], 'you-9']);
});
