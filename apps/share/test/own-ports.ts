// A test that imports this, and every process it starts, is given ports for port 0 from a block of its own, so two can't
// get the same. The share has the system pick free ports and lets them go before the apps listen on them
// (../src/ports.ts), and another test can be given one in between. The blocks are below the ports a system picks from by
// itself; a block is a process's while it holds the block's first port.
import {once} from 'node:events';
import net from 'node:net';

const SIZE = 200;
/** A block no other process has: its first port, held until this process ends. The SIZE - 1 after it are its own. */
export async function ownBlock() {
  for (;;) {
    const first = 10_000 + SIZE * Math.floor(Math.random() * 100);
    const holder = net.createServer().unref().listen(first, '127.0.0.1');
    if (
      await once(holder, 'listening').then(
        () => true,
        () => false,
      )
    )
      return first;
  }
}

const first = await ownBlock();
const {listen} = net.Server.prototype;
let next = 0;
net.Server.prototype.listen = function (this: net.Server, port?: unknown, ...more: unknown[]) {
  return Reflect.apply(listen, this, [port === 0 ? first + 1 + (next++ % (SIZE - 1)) : port, ...more]);
} as typeof listen;
process.env.NODE_OPTIONS = `${process.env.NODE_OPTIONS ?? ''} --import=${import.meta.url}`.trim();
