import {once} from 'node:events';
import net from 'node:net';

/** `count` free ports of this computer, each a different one and none of them `taken`. Each is held until the last is
 *  found: one let go before may be given out again at once. */
export async function freePorts(count: number, taken?: number) {
  const held: net.Server[] = [];
  const ports: number[] = [];
  while (ports.length < count) {
    const holder = net.createServer().listen(0, '127.0.0.1');
    await once(holder, 'listening');
    held.push(holder);
    const {port} = holder.address() as net.AddressInfo;
    if (port !== taken) ports.push(port);
  }
  await Promise.all(held.map(holder => once(holder.close(), 'close')));
  return ports;
}
