// Stand-ins for `tailscale`, `tailscaled`, `pasta` and what runs inside it, and for what Tailscale does with a request:
// no test signs in to Tailscale, and none touches the computer's own.
import '../../../scripts/own-folders.mts';
import {appendFileSync, chmodSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import {delimiter, join} from 'node:path';

export const domain = 'tail1234.ts.net';

// what `tailscale` does, over files in the stand's folder: `signed-out`, `funnel-off` and `https-off` are what the person
// has not done yet, and removing one does it; `old` is a Tailscale from before a socket could be served
const tailscale = (stand: string) => `#!/usr/bin/env node
const fs = require('node:fs');
const at = name => ${JSON.stringify(stand)} + '/' + name;
const has = name => fs.existsSync(at(name));
const read = (name, else_) => (has(name) ? JSON.parse(fs.readFileSync(at(name))) : else_);
const write = (name, value) => {
  fs.writeFileSync(at(name + '.' + process.pid), JSON.stringify(value));
  fs.renameSync(at(name + '.' + process.pid), at(name));
};
const done = name => new Promise(resolve => {
  const timer = setInterval(() => has(name) || (clearInterval(timer), resolve()), 30);
});
const args = process.argv.slice(2);
if (!fs.existsSync(args.shift().slice('--socket='.length))) process.exit(1);
const node = () => read('node.json', {name: 'furuta'});
const asks = args[0] === 'status' || args[1] === 'status';
if (!asks) fs.appendFileSync(at('ran'), args.join(' ') + '\\n');
(async () => {
  if (args[0] === 'status') {
    console.log(JSON.stringify(has('signed-out')
      ? {BackendState: 'NeedsLogin', AuthURL: ''}
      : {Version: has('old') ? '1.92.3-tabc' : '1.102.5-tabc', BackendState: 'Running', Self: {DNSName: node().name + '.${domain}.', UserID: 7}, User: {7: {LoginName: 'ada@example.com'}}}));
  } else if (args[0] === 'up') {
    process.stderr.write('\\nTo authenticate, visit:\\n\\n\\thttps://login.tailscale.com/a/1234abcd\\n\\n');
    await done('signed-out');
    write('node.json', {name: args.find(a => a.startsWith('--hostname=')).slice('--hostname='.length)});
  } else if (args[1] === 'status') {
    console.log(JSON.stringify(read('serve.json', {})));
  } else if (args[1] === 'reset') {
    write('serve.json', {});
  } else {
    const where = node().name + '.${domain}:' + args.find(a => a.startsWith('--https=')).slice('--https='.length);
    const off = args.at(-1) === 'off';
    const waits = args[0] === 'funnel' ? 'funnel-off' : 'https-off';
    // the funnel command asks for Funnel to be switched on before anything, when it switches off too
    if ((!off || args[0] === 'funnel') && has(waits)) {
      console.log('This is not enabled on your tailnet.\\nTo enable, visit:\\n\\n         https://login.tailscale.com/f/funnel?node=n1\\n');
      await done(waits);
    }
    const serve = {Web: {}, AllowFunnel: {}, ...read('serve.json', {})};
    delete serve.Web[where];
    delete serve.AllowFunnel[where];
    if (!off) {
      serve.Web[where] = {Handlers: {'/': {Proxy: args.at(-1)}}};
      if (args[0] === 'funnel') serve.AllowFunnel[where] = true;
    }
    write('serve.json', serve);
  }
})();
`;

// `broken` is one that doesn't start, `chatty` one that says more than its log keeps
const tailscaled = (stand: string) => `#!/usr/bin/env node
const fs = require('node:fs');
if (fs.existsSync(${JSON.stringify(join(stand, 'broken'))})) {
  console.error('2026/01/02 03:04:05 getLocalBackend error: https://login.tailscale.com/a/1234abcd: permission denied.');
  console.error('2026/01/02 03:04:05 flushing log.\\n2026/01/02 03:04:05 logger closing down');
  process.exit(1);
}
if (fs.existsSync(${JSON.stringify(join(stand, 'chatty'))})) {
  for (let i = 0; i < 3000; i++) process.stderr.write('x'.repeat(1023) + '\\n');
  process.stderr.write('the last line\\n');
}
const socket = process.argv.find(a => a.startsWith('--socket=')).slice('--socket='.length);
fs.writeFileSync(${JSON.stringify(join(stand, 'tailscaled.args'))}, process.argv.slice(2).join('\\n'));
fs.writeFileSync(${JSON.stringify(join(stand, 'tailscaled.pid'))}, String(process.pid));
fs.writeFileSync(socket, '');
process.on('SIGTERM', () => {
  fs.rmSync(socket, {force: true});
  process.exit(0);
});
setInterval(() => {}, 1000);
`;

export type Reply = {status: number; headers: http.IncomingHttpHeaders; text: string};

// what a network of its own gives the program that asks for this computer's ports: nobody answers
const apart = `const net = require('node:net');
net.connect = () => {
  const socket = new net.Socket();
  process.nextTick(() => socket.destroy(Error('ECONNREFUSED')));
  return socket;
};
`;

/** The stand-ins in `dir`: what goes before PATH, what they were given, and a browser at an address of theirs. */
export function tailnet(dir: string) {
  const stand = join(dir, 'tailnet'),
    bin = join(stand, 'bin');
  mkdirSync(bin, {recursive: true});
  const put = (name: string, text: string) => {
    writeFileSync(join(bin, name), text);
    chmodSync(join(bin, name), 0o755);
  };
  put('tailscale', tailscale(stand));
  put('tailscaled', tailscaled(stand));
  // `forwards`: a pasta that doesn't keep its network apart; `unknown`: an older one that doesn't know what it is told
  writeFileSync(join(stand, 'apart.cjs'), apart);
  put(
    'pasta',
    `#!/bin/sh
printf '%s\\n' "$@" >'${stand}/pasta.args'
[ ! -e '${stand}/unknown' ] || { echo "pasta: unrecognized option '--no-map-gw'" >&2; exit 1; }
while [ "$1" != -- ]; do shift; done
shift
[ -e '${stand}/forwards' ] || export NODE_OPTIONS='--require=${stand}/apart.cjs'
# as pasta does, which gives what it runs nowhere to write to
exec "$@" >/dev/null 2>&1
`,
  );
  put('unshare', '#!/bin/sh\n[ "$1" = --mount ] && shift\nexec "$@"\n');
  put('mount', `#!/bin/sh\necho "$@" >>'${stand}/mounted'\n`);
  // avahi, asked for the name it publishes: the one in `mdns-name`, and no avahi where there is none
  put('busctl', `#!/bin/sh\n[ -e '${stand}/mdns-name' ] || exit 1\nprintf 's "%s"\\n' "$(cat '${stand}/mdns-name')"\n`);
  const file = (name: string) => join(stand, name);
  const said = (name: string) => (existsSync(file(name)) ? readFileSync(file(name), 'utf8') : undefined);
  const serve = () =>
    JSON.parse(said('serve.json') ?? '{}') as {
      Web?: Record<string, {Handlers: {'/': {Proxy: string}}}>;
      AllowFunnel?: Record<string, boolean>;
    };
  return {
    path: bin + delimiter + process.env.PATH,
    /** The name avahi says it publishes. */
    publishes: (name: string) => writeFileSync(file('mdns-name'), name),
    said,
    serve,
    /** What `tailscale` was told to do, in order. */
    ran: () => said('ran')?.trimEnd().split('\n') ?? [],
    /** Something the person has not done yet (`signed-out`, `funnel-off`, `https-off`), and that they have now; or a fault. */
    not: (name: string) => appendFileSync(file(name), ''),
    done: (name: string) => rmSync(file(name), {force: true}),
    /** The node's name is changed in Tailscale. */
    rename: (name: string) => writeFileSync(file('node.json'), JSON.stringify({name})),
    /** A request at `address`, as Tailscale hands it on: status 0 where it hands nothing on. */
    request(address: string, path: string, how: {method?: string; headers?: Record<string, string>; body?: string; from?: string} = {}) {
      const url = new URL(address);
      const proxy = serve().Web?.[url.hostname + ':' + (url.port || 443)]?.Handlers['/'].Proxy;
      const none: Reply = {status: 0, headers: {}, text: ''};
      if (!proxy) return Promise.resolve(none);
      return new Promise<Reply>(resolve => {
        const req = http.request(
          {
            socketPath: proxy.slice('unix:'.length),
            path,
            method: how.method ?? (how.body === undefined ? 'GET' : 'POST'),
            agent: false,
            headers: {
              ...how.headers,
              host: 'localhost',
              'x-forwarded-host': url.host,
              'x-forwarded-proto': 'https',
              'x-forwarded-for': how.from ?? '203.0.113.7',
            },
          },
          res => {
            let text = '';
            res.on('data', d => (text += d));
            res.on('end', () => resolve({status: res.statusCode!, headers: res.headers, text}));
          },
        );
        req.on('error', () => resolve({...none, status: 502})).end(how.body);
      });
    },
  };
}
