// The proof that nothing of this computer can be reached from the network Paperboat's Tailscale runs in: tailscaled hands
// what reaches the node to 127.0.0.1 there. The share listens on this computer's own loopback, and before tailscaled
// starts a program in that network asks for it. pasta's defaults differ between its versions, so what counts is what
// answers, not what pasta was asked for.
import net from 'node:net';

/**
 * Run with `node -e <ask> <file> <ports>` in the isolated network: asks for the ports at both loopback addresses and at
 * the gateways, writes what answered to the file, and fails where something did.
 */
export const ask = `
const net = require('node:net'), fs = require('node:fs');
const [file, ports] = process.argv.slice(1);
const rows = name => {
  try {
    return fs.readFileSync(name, 'utf8').trim().split('\\n').map(line => line.trim().split(/\\s+/));
  } catch {
    return [];
  }
};
const hosts = ['127.0.0.1', '::1'];
for (const [, to, via] of rows('/proc/net/route'))
  if (to === '00000000' && via !== to) hosts.push(via.match(/../g).reverse().map(byte => parseInt(byte, 16)).join('.'));
for (const [to, length, , , via, , , , , name] of rows('/proc/net/ipv6_route'))
  if (length === '00' && /^0+$/.test(to) && !/^0+$/.test(via))
    hosts.push(via.match(/.{4}/g).join(':') + (via.startsWith('fe80') ? '%' + name : ''));
const answers = (host, port) => new Promise(done => {
  const socket = net.connect({host, port});
  const end = answered => {
    socket.destroy();
    done(answered ? host + ' ' + port : '');
  };
  socket.setTimeout(2000, () => end(false));
  socket.once('connect', () => end(true));
  socket.once('error', () => end(false));
});
Promise.all(hosts.flatMap(host => ports.split(',').map(port => answers(host, Number(port))))).then(found => {
  const reached = found.filter(Boolean);
  fs.writeFileSync(file, JSON.stringify({reached}));
  process.exit(reached.length ? 1 : 0);
});
`;

/** Listeners on this computer's own loopback, which nothing in the isolated network may reach. */
export async function bait() {
  let reached = false;
  const servers: net.Server[] = [];
  const ports: number[] = [];
  for (const host of ['127.0.0.1', '::1']) {
    const server = net.createServer(socket => {
      reached = true;
      socket.destroy();
    });
    try {
      await new Promise<void>((resolve, reject) => server.once('error', reject).listen(0, host, () => resolve()));
    } catch (error) {
      if (host === '127.0.0.1') throw error;
      continue; // a computer without IPv6 has no ::1
    }
    servers.push(server);
    ports.push((server.address() as net.AddressInfo).port);
  }
  return {
    ports,
    reached: () => reached,
    close() {
      for (const server of servers) server.close();
    },
  };
}
