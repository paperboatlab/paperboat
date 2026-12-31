// A hub on a server, and somebody at another computer: `paperboat share` of the installed Paperboat, and a Chromium in a
// network namespace of its own. Tailscale, which gives the share its address, is stood in (apps/share/test/tailnet.ts);
// what Tailscale Serve does with a request is done here, over TLS with a key made for the run.
import {chromium, type Browser} from '@playwright/test';
import {execFileSync, spawn, type ChildProcess} from 'node:child_process';
import {once} from 'node:events';
import {chmodSync, mkdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import http from 'node:http';
import https from 'node:https';
import {delimiter, join} from 'node:path';
import type {Duplex} from 'node:stream';
import {chromiumPath} from './browser.ts'; // before the stand-ins: it reads HOME
import {domain, tailnet} from '../apps/share/test/tailnet.ts';
import {bin, env, here, root} from './lib.ts';

/** The name the stand-in gives this computer, and so the address of its shared hubs. */
export const node = `furuta.${domain}`;

/** What Tailscale Serve does: TLS, and each request handed on to the socket it was told of, saying who asked for what. */
async function front(dir: string, served: () => string | undefined) {
  const key = join(dir, 'key.pem'),
    cert = join(dir, 'cert.pem'),
    socket = join(dir, 'front.sock');
  execFileSync(
    'openssl',
    [
      ...['req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:prime256v1', '-nodes', '-days', '1'],
      ...['-keyout', key, '-out', cert, '-subj', `/CN=${node}`, '-addext', `subjectAltName=DNS:${node}`],
    ],
    {stdio: 'ignore'},
  );
  const open = new Set<Duplex>();
  const on = (req: http.IncomingMessage) => {
    const target = served();
    if (!target) return;
    return http.request({
      socketPath: target,
      method: req.method,
      path: req.url,
      agent: false,
      headers: {
        ...req.headers,
        host: 'localhost',
        'x-forwarded-host': req.headers.host,
        'x-forwarded-proto': 'https',
        'x-forwarded-for': '203.0.113.7',
      },
    });
  };
  const server = https.createServer({key: readFileSync(key), cert: readFileSync(cert)}, (req, res) => {
    const up = on(req);
    if (!up) return void res.writeHead(502).end();
    up.on('response', answer => {
      res.writeHead(answer.statusCode ?? 502, answer.rawHeaders);
      res.flushHeaders();
      answer.pipe(res, {end: false});
      answer.on('end', () => {
        res.addTrailers(answer.trailers as http.OutgoingHttpHeaders);
        res.end();
      });
      answer.on('error', () => res.destroy());
    });
    up.on('error', () => (res.headersSent ? res.destroy() : res.writeHead(502).end()));
    res.on('close', () => up.destroy());
    req.pipe(up);
  });
  server.on('upgrade', (req, from, head) => {
    const up = on(req);
    if (!up) return void from.destroy();
    open.add(from);
    from.on('error', () => from.destroy()).on('close', () => open.delete(from));
    up.on('upgrade', (answer, to, first) => {
      const headers = answer.rawHeaders.reduce((text, h, i) => text + h + (i % 2 ? '\r\n' : ': '), '');
      from.write(`HTTP/1.1 101 Switching Protocols\r\n${headers}\r\n`);
      if (first.length) from.write(first);
      to.on('error', () => from.destroy()).on('close', () => from.destroy());
      from.on('close', () => to.destroy());
      to.pipe(from).pipe(to);
    });
    up.on('response', () => from.destroy());
    up.on('error', () => from.destroy());
    up.end(head);
  });
  server.listen(socket);
  await once(server, 'listening');
  chmodSync(socket, 0o600);
  return {
    socket,
    close() {
      for (const s of open) s.destroy();
      server.closeAllConnections();
      server.close();
    },
  };
}

/** The first whole JSON value a child prints. */
function printed<T>(child: ChildProcess, said: () => string): Promise<T> {
  return new Promise((resolve, reject) => {
    let out = '';
    child.stdout?.on('data', data => {
      out += data;
      try {
        resolve(JSON.parse(out.slice(out.indexOf('{'))) as T);
      } catch {}
    });
    child.once('exit', code => reject(new Error(`paperboat share ended (${code}): ${said()}`)));
  });
}

export type Served = {
  /** `https://<node>`. */
  origin: string;
  /** The hub's address, `<origin>/h/<id>/`. */
  url: string;
  /** Makes its opener the host, once. */
  link: string;
  /** The browser on the other computer. */
  browser: Browser;
  stop(): Promise<void>;
};

/** Shares the hub in `folder` as `paperboat share <folder> --open tailscale` does from a terminal. */
export async function shareHub(folder: string): Promise<Served> {
  const dir = join(root, 'server');
  rmSync(dir, {recursive: true, force: true});
  mkdirSync(dir, {recursive: true});
  const stand = tailnet(dir);
  const stubs = stand.path.split(delimiter)[0];
  // no user's systemd: the service runs in this terminal, and nothing is installed or enabled for anybody
  for (const name of ['systemctl', 'loginctl']) {
    writeFileSync(join(stubs, name), '#!/bin/sh\nexit 1\n');
    chmodSync(join(stubs, name), 0o755);
  }
  const served = () => Object.values(stand.serve().Web ?? {})[0]?.Handlers['/'].Proxy.slice('unix:'.length);
  const door = await front(dir, served);
  const own: Record<string, string> = {...env, PATH: `${stubs}${delimiter}${env.PATH}`};
  delete own.DBUS_SESSION_BUS_ADDRESS;
  const child = spawn(bin, ['share', folder, '--open', 'tailscale', '--json'], {env: own, stdio: ['ignore', 'pipe', 'pipe']});
  let said = '';
  child.stderr?.on('data', data => (said += data));
  const stopShare = async () => {
    if (child.exitCode !== null || child.signalCode !== null) return;
    const ended = once(child, 'exit');
    child.kill('SIGTERM');
    await ended;
  };
  try {
    const row = await printed<{url: string; link: string}>(child, () => said);
    const wrapper = join(dir, 'browser.sh');
    const inside = [process.execPath, '--experimental-strip-types', join(here, 'netns.ts'), door.socket, chromiumPath];
    writeFileSync(
      wrapper,
      `#!/bin/sh\nexec /usr/bin/unshare --user --map-root-user --net ${inside.map(word => `'${word}'`).join(' ')} "$@"\n`,
    );
    chmodSync(wrapper, 0o755);
    const browser = await chromium.launch({
      executablePath: wrapper,
      args: [`--host-resolver-rules=MAP ${node} 127.0.0.1`, '--no-proxy-server', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'],
      env: own,
    });
    return {
      origin: `https://${node}`,
      url: row.url,
      link: row.link,
      browser,
      async stop() {
        await browser.close().catch(() => {});
        await stopShare();
        door.close();
      },
    };
  } catch (error) {
    await stopShare();
    door.close();
    throw new Error(`${(error as Error).message}\nthe share said:\n${said}`);
  }
}
