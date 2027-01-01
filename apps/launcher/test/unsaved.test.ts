// The question an app's window is asked as it closes with unsaved work (electron/unsaved.ts, paperboat#698): what is
// shown and saved, and that no page can keep the window. The window and the view over it are stood in for.
import assert from 'node:assert/strict';
import {mock, test} from 'node:test';
import {closeQuestions, readFiles, readWhy, WAITS, type Question} from '../electron/unsaved.ts';

mock.timers.enable({apis: ['setTimeout']});

/** An app window of id 1: `close()` goes through the question first, as main.ts has it, then `page` may hold it. */
function rig() {
  const log: string[] = [];
  const shown: Question[] = [];
  let saving = 0; // the n of the last save asked for
  let quitting = false;
  let gone: (drawn: boolean) => void = () => {};
  const closed: (() => void)[] = [];
  const state = {destroyed: false, holds: false}; // holds: the page's beforeunload keeps the window
  const w = {
    webContents: {id: 1},
    close() {
      if (state.destroyed || closes.hold(w)) return;
      if (state.holds && !closes.givenUp(1)) return void log.push('held by the page');
      w.destroy();
    },
    destroy() {
      state.destroyed = true;
      log.push('closed');
      for (const f of closed.splice(0)) f();
      closes.forget(1);
    },
    isDestroyed: () => state.destroyed,
    once: (_: 'closed', f: () => void) => void closed.push(f),
  };
  const closes = closeQuestions<typeof w>({
    open: (_, g) => ((gone = g), void log.push('asked')),
    say: (_, q) => void shown.push(q),
    close: () => void log.push('question gone'),
    save: (_, n) => ((saving = n), void log.push('save')),
    stays: () => ((quitting = false), void log.push('stays')),
    quitting: () => quitting,
    quit: () => void log.push('quit'),
  });
  return {
    w,
    closes,
    log,
    state,
    quit: () => (quitting = true),
    gone: (drawn: boolean) => gone(drawn),
    n: () => saving,
    last: () => shown.at(-1),
  };
}

test('a page that names no file is not asked about here', () => {
  const r = rig();
  r.w.close();
  assert.deepEqual(r.log, ['closed']);
});

test('a close asks by name, and another while it asks is ignored', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md', 'model.mo']);
  r.w.close();
  r.w.close();
  assert.deepEqual(r.log, ['asked']);
  assert.deepEqual(r.closes.question(1), {files: ['notes.md', 'model.mo']});
});

test('Cancel keeps the window, and the next close asks again', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.closes.answer(1, 'cancel');
  assert.deepEqual(r.log, ['asked', 'question gone', 'stays']);
  r.w.close();
  assert.equal(r.log.at(-1), 'asked');
});

test("Don't save closes the window though its page holds it", () => {
  const r = rig();
  r.state.holds = true;
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.closes.answer(1, 'discard');
  assert.deepEqual(r.log, ['asked', 'question gone', 'closed']);
});

test("Don't save closes a window whose page hangs", () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.w.close = () => {}; // the page never answers Chromium's question
  r.closes.answer(1, 'discard');
  assert.ok(!r.state.destroyed);
  mock.timers.tick(WAITS.close);
  assert.ok(r.state.destroyed);
});

test('Save closes once the page says it saved and has taken its names back', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.closes.answer(1, 'save');
  assert.deepEqual(r.last(), {files: ['notes.md'], saving: true});
  r.closes.saved(1, r.n());
  assert.ok(!r.state.destroyed, 'the names are still there');
  r.closes.declare(1, []);
  assert.deepEqual(r.log, ['asked', 'save', 'question gone', 'closed']);
});

test('a page that takes its names back before it answers closes on the answer', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.closes.answer(1, 'save');
  r.closes.declare(1, []);
  assert.ok(!r.state.destroyed, 'not before it says it saved');
  r.closes.saved(1, r.n());
  assert.ok(r.state.destroyed);
});

test('a failed save keeps the window and says why; Save tries again', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md', 'model.mo']);
  r.w.close();
  r.closes.answer(1, 'save');
  r.closes.declare(1, ['model.mo']); // one was written
  r.closes.saved(1, r.n(), 'model.mo: permission denied');
  assert.deepEqual(r.last(), {files: ['model.mo'], why: 'model.mo: permission denied'});
  assert.ok(!r.state.destroyed);
  r.closes.answer(1, 'save');
  r.closes.declare(1, []);
  r.closes.saved(1, r.n());
  assert.ok(r.state.destroyed);
});

test("a page that doesn't answer a save is waited for only so long, and can't keep the window", () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.closes.answer(1, 'save');
  const first = r.n();
  r.closes.answer(1, 'discard'); // only Cancel while it saves
  assert.ok(!r.state.destroyed);
  mock.timers.tick(WAITS.save);
  assert.equal(r.last()!.why, 'no answer after 30 seconds');
  r.closes.saved(1, first); // too late
  assert.ok(!r.state.destroyed);
  r.closes.answer(1, 'discard');
  assert.ok(r.state.destroyed);
});

test('Cancel while it saves keeps the window, and the late answer does nothing', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.closes.answer(1, 'save');
  r.closes.answer(1, 'cancel');
  r.closes.declare(1, []);
  r.closes.saved(1, r.n());
  assert.deepEqual(r.log, ['asked', 'save', 'question gone', 'stays']);
});

test('a save that says it worked and leaves names is a failed one', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.closes.answer(1, 'save');
  r.closes.saved(1, r.n());
  mock.timers.tick(WAITS.list);
  assert.equal(r.last()!.why, 'not everything was saved');
  assert.ok(!r.state.destroyed);
});

test('a quit goes on once the question is answered, and not after Cancel', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.quit();
  r.w.close();
  r.closes.answer(1, 'cancel');
  r.w.close(); // a plain close now
  r.closes.answer(1, 'discard');
  assert.ok(!r.log.includes('quit'));

  const s = rig();
  s.closes.declare(1, ['notes.md']);
  s.quit();
  s.w.close();
  s.closes.answer(1, 'discard');
  assert.deepEqual(s.log.slice(-2), ['closed', 'quit']);
});

test('a question that never draws does not leave a window nobody can close', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.gone(false);
  assert.deepEqual(r.log, ['asked', 'question gone', 'closed']); // closed as before: by what the page itself holds
});

test('a question that goes by itself after it drew leaves the window as it was', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.w.close();
  r.gone(true);
  assert.deepEqual(r.log, ['asked', 'question gone', 'stays']);
});

test('another page in the window forgets what the one before said', () => {
  const r = rig();
  r.closes.declare(1, ['notes.md']);
  r.closes.forget(1);
  r.w.close();
  assert.deepEqual(r.log, ['closed']);
});

test("what a page says is text: one line each, short, and nothing that isn't a name", () => {
  assert.deepEqual(readFiles('notes.md'), []);
  assert.deepEqual(readFiles([1, null, {toString: () => 'x'}, '', '  ', 'a\nb\u0000c.md', 'ünïcode 📄.md']), ['a b c.md', 'ünïcode 📄.md']);
  const [long] = readFiles(['📄'.repeat(5000)]);
  assert.equal(Array.from(long).length, 200);
  assert.ok(long.endsWith('…'));
  assert.equal(readFiles(Array(5000).fill('a.md')).length, 1000);
  assert.equal(readWhy(''), 'the app gave no reason');
  assert.equal(readWhy('no\r\nroom'), 'no room');
});

test('a running calculation is shown in the same question and does not ask twice after Save', () => {
  const r = rig();
  r.state.holds = true;
  r.closes.declare(1, ['model.mo'], true);
  r.w.close();
  assert.deepEqual(r.closes.question(1), {files: ['model.mo'], running: true});
  r.closes.answer(1, 'save');
  assert.deepEqual(r.closes.question(1), {files: ['model.mo'], running: true, saving: true});
  r.closes.declare(1, [], true);
  r.closes.saved(1, 1);
  assert.deepEqual(r.log.slice(-1), ['closed']);
});

test('running state updates live while the question is open and clears on forget', () => {
  const r = rig();
  r.closes.declare(1, ['model.mo'], false);
  r.w.close();
  assert.deepEqual(r.closes.question(1), {files: ['model.mo']});
  r.closes.declare(1, ['model.mo'], true);
  assert.deepEqual(r.closes.question(1), {files: ['model.mo'], running: true});
  r.closes.declare(1, ['model.mo'], false);
  assert.deepEqual(r.closes.question(1), {files: ['model.mo']});
  r.closes.forget(1);
  r.closes.declare(1, ['model.mo']);
  r.w.close();
  assert.deepEqual(r.closes.question(1), {files: ['model.mo']});
});
