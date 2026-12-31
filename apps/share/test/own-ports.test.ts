import {test} from 'node:test';
import assert from 'node:assert/strict';
import {once} from 'node:events';
import net from 'node:net';

import './own-ports.ts';

test('a port of the block that is in use is passed over for port 0', async t => {
  let ran = 0;
  const open = async (port: number) => {
    const server = net.createServer().listen(port, '127.0.0.1', () => ran++);
    t.after(() => void server.close());
    await once(server, 'listening');
    return (server.address() as net.AddressInfo).port;
  };
  const first = await open(0);
  await open(first + 1);
  assert.equal(await open(0), first + 2);
  assert.equal(ran, 3); // each listen's own call, once
});
