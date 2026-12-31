// The streams the Launcher's pages follow (electron/pageStreams.ts): stopped with their page, and let go once over.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {pageStreams} from '../electron/pageStreams.ts';

// a stream as the CLI transport gives one: `done` once its command has exited, whether stopped or by itself
function stream() {
  const s = {
    stopped: false,
    end: () => {},
    stop: () => void ((s.stopped = true), s.end()),
    done: Promise.resolve(),
  };
  s.done = new Promise<void>(r => (s.end = r));
  return s;
}

test('a stream that ends by itself is let go', async () => {
  const streams = pageStreams(),
    events = stream();
  streams.follow(1, 1, events);
  events.end(); // paperboatd restarted: the CLI exits
  await events.done;
  assert.equal(streams.size, 0);
});

test('the page is told of a stream that ended by itself, not of one it stopped', async () => {
  const streams = pageStreams(),
    ended: number[] = [],
    one = stream(),
    other = stream();
  streams.follow(1, 1, one, () => ended.push(1));
  streams.follow(1, 2, other, () => ended.push(2));
  streams.stop(1, 2);
  one.end();
  await Promise.all([one.done, other.done]);
  assert.deepEqual(ended, [1]);
});

test('one under the same id takes the place of the last, and stays when the last is over', async () => {
  const streams = pageStreams(),
    before = stream(),
    after = stream();
  streams.follow(1, 1, before);
  streams.follow(1, 1, after); // the page reloaded: its ids start again
  assert.equal(before.stopped, true);
  await before.done;
  assert.equal(streams.size, 1);
  streams.stop(1, 1);
  assert.equal(after.stopped, true);
  assert.equal(streams.size, 0);
});

test('a page that goes stops its own streams, no other page its', () => {
  const streams = pageStreams(),
    all = [stream(), stream(), stream()];
  streams.follow(1, 1, all[0]);
  streams.follow(1, 2, all[1]);
  streams.follow(11, 1, all[2]);
  streams.stopPage(1);
  assert.deepEqual(
    all.map(s => s.stopped),
    [true, true, false],
  );
  assert.equal(streams.size, 1);
});
