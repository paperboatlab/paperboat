import {once} from 'node:events';
import {readFileSync, writeFileSync} from 'node:fs';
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

/** The port `file` has from the last time, when nothing holds it and it isn't one of `taken`; else `free`, which `file`
 *  has then. */
export async function lastPort(file: string, free: number, taken: readonly (number | undefined)[]) {
  let last = 0;
  try {
    last = Number(readFileSync(file, 'utf8'));
  } catch {
    // never written
  }
  if (Number.isInteger(last) && last > 0 && last < 65536 && !taken.includes(last)) {
    const holder = net.createServer().listen(last, '127.0.0.1');
    try {
      await once(holder, 'listening');
      await once(holder.close(), 'close');
      return last;
    } catch {
      // something else has it now
    }
  }
  keepPort(file, free);
  return free;
}

/** `file` has `port` from now on. */
export const keepPort = (file: string, port: number) => writeFileSync(file, String(port), {mode: 0o600});
