// What a remote hub's page may send a request to (main.ts's handler). The page comes from another computer, so this
// computer and the local network are not its to reach, but for its hub's own address. No electron import, so the test
// reads it.

const ipv4 = (a: number, b: number) =>
  a === 0 ||
  a === 10 ||
  a === 127 ||
  (a === 100 && b >= 64 && b < 128) ||
  (a === 169 && b === 254) ||
  (a === 172 && b >= 16 && b < 32) ||
  (a === 192 && b === 168);

/** This computer or the local network, by the address as written (a URL's hostname): no name is looked up. */
function nearby(hostname: string) {
  const host = hostname.replace(/^\[|\]$/g, '').replace(/\.$/, '');
  if (host.includes(':')) {
    const mapped = /^::ffff:([0-9a-f]{1,4}):[0-9a-f]{1,4}$/.exec(host); // an IPv4 address in an IPv6 one
    if (mapped) return ipv4(parseInt(mapped[1], 16) >> 8, parseInt(mapped[1], 16) & 255);
    return host === '::' || host === '::1' || /^(f[cd]|fe[89ab])/.test(host);
  }
  const four = /^(\d+)\.(\d+)\.\d+\.\d+$/.exec(host);
  if (four) return ipv4(Number(four[1]), Number(four[2]));
  return !host.includes('.') || host.endsWith('.local') || host.endsWith('.localhost'); // localhost, a router's name
}

/** Whether a request goes out. `hubs`: the addresses of the hub the asking window is on. */
export function mayReach(url: string, hubs: readonly string[]) {
  const to = new URL(url);
  // no server is asked for what the page holds itself; a file is this computer's
  if (to.protocol === 'data:' || to.href === 'about:blank') return true;
  if (to.protocol === 'file:') return false;
  const origin = to.origin.replace(/^ws/, 'http'), // a blob's is its maker's
    own = hubs.some(h => new URL(h).origin === origin);
  return own || (to.protocol !== 'blob:' && !nearby(to.hostname));
}
