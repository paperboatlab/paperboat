// What runs in the browser's network namespace (server.ts): a loopback of its own, on it port 443 handed on to the
// socket where Tailscale Serve's place is taken, and the browser. Nothing else of this computer's is reached from there.
//   node netns.ts <socket> <browser> <the browser's arguments>...
import {execFileSync, spawn} from 'node:child_process';
import net from 'node:net';

const [front, browser, ...args] = process.argv.slice(2);
execFileSync('ip', ['link', 'set', 'lo', 'up']);

net
  .createServer(from => {
    const to = net.connect(front);
    from.on('error', () => to.destroy());
    to.on('error', () => from.destroy());
    from.pipe(to).pipe(from);
  })
  .listen(443, '127.0.0.1', () => {
    // 3 and 4: the pipe Playwright drives the browser by
    const child = spawn(browser, args, {stdio: ['inherit', 'inherit', 'inherit', 3, 4]});
    for (const signal of ['SIGTERM', 'SIGINT', 'SIGHUP'] as const) process.on(signal, () => child.kill(signal));
    child.on('exit', code => process.exit(code ?? 1));
  });
