// What the kit's hooks hear of paperboatd (src/listen.ts): each event once, from when they listen, also when the client's
// list of them is full and drops its oldest.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createClient, type Transport} from '@paperboat/client/browser';
import {listen} from '../src/listen.ts';

test('each event of paperboatd is heard once, and only from when somebody listens', () => {
  let says: (item: unknown) => void = () => {};
  const transport: Transport = {
    call: async () => [],
    stream: (_argv, on) => ((says = on), {stop: () => {}, done: new Promise(() => {})}),
  };
  const client = createClient(transport);
  const unwatch = client.watch();
  says({event: 'before'});
  const heard: unknown[] = [];
  const stop = listen(client, e => heard.push(e));
  says({event: 'list.changed'});
  void client.run('app list'); // the store changes for other reasons too
  says({event: 'list.changed'});
  assert.deepEqual(heard, Array(2).fill({type: 'runtime', event: {event: 'list.changed'}}));
  for (let i = 0; i < 300; i++) says({event: `more ${i}`});
  assert.equal(heard.length, 302);
  assert.deepEqual(heard.at(-1), {type: 'runtime', event: {event: 'more 299'}});
  stop();
  says({event: 'after'});
  assert.equal(heard.length, 302);
  unwatch();
});
