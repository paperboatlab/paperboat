import http, {type IncomingMessage, type ServerResponse} from 'node:http';
import type {Duplex} from 'node:stream';
import {randomBytes, timingSafeEqual, createHash} from 'node:crypto';
import {sendSignInPage} from '@paperboatlab/ui/sign-in-server';

import {people} from '@paperboatlab/collab/presence';
import type {Julix} from './julix.ts';
import {createLauncherService, type LauncherProvider} from './launcher.ts';

type App = 'malachite' | 'simplicial';
export type Hub = {
  id: string;
  name: string;
  token: string;
  ports: Record<App, number>;
  // Only an explicitly provisioned station for this hub can be proxied.
  station?: number;
  julix?: Julix;
  launcher?: LauncherProvider;
  readCode: () => string | null;
};
type Session = {
  id: string;
  actor: string;
  name: string;
  color: number;
  windows: Map<string, {path: string | null; seen: number}>;
  expires: number;
  code: Buffer;
  close: Set<() => void>;
};
const random = () => randomBytes(32).toString('hex');
const digest = (s: string) => createHash('sha256').update(s.replace(/[\s-]/g, '').toLowerCase()).digest();
const host = '127.0.0.1';
const week = 7 * 86400_000;
function pick(headers: http.IncomingHttpHeaders, keys: string[]) {
  const clean: http.OutgoingHttpHeaders = {};
  for (const key of keys) if (headers[key] !== undefined) clean[key] = headers[key];
  return clean;
}
function redirect(res: ServerResponse, location: string) {
  res.writeHead(303, {location}).end();
}
function deny(res: ServerResponse, status = 403) {
  if (res.headersSent) res.destroy();
  else res.writeHead(status).end();
}
async function jsonBody(req: IncomingMessage) {
  if (req.headers['content-type']?.split(';')[0] !== 'application/json') return undefined;
  let body = '';
  for await (const part of req) {
    body += part;
    if (body.length > 8192) return undefined;
  }
  try {
    return JSON.parse(body) as unknown;
  } catch {
    return undefined;
  }
}
function sendJson(res: ServerResponse, status: number, payload: unknown) {
  res.writeHead(status, {'content-type': 'application/json'}).end(JSON.stringify(payload));
}
async function form(req: IncomingMessage) {
  if (req.headers['content-type']?.split(';')[0] !== 'application/x-www-form-urlencoded') return;
  let body = '';
  for await (const part of req) {
    body += part;
    if (body.length > 4096) return;
  }
  return new URLSearchParams(body);
}
export function gateway(hubs: Hub[], origin: string, lifetime = week) {
  const expected = new URL(origin);
  if (expected.origin !== origin) throw Error('Expected an exact origin');
  const contexts = new Map<string, ReturnType<typeof context>>();
  const ports = new Set<number>();
  for (const hub of hubs) {
    if (!/^[a-zA-Z0-9_-]+$/.test(hub.id) || contexts.has(hub.id) || hub.token.length < 32 || !hub.name) throw Error('Invalid hub');
    for (const port of [
      ...Object.values(hub.ports),
      ...(hub.julix ? [hub.julix.port] : []),
      ...(hub.station === undefined ? [] : [hub.station]),
    ]) {
      if (!Number.isInteger(port) || port < 1 || port > 65535 || ports.has(port)) throw Error('Expected distinct local ports');
      ports.add(port);
    }
    contexts.set(hub.id, context(hub));
  }
  function context(hub: Hub) {
    const base = '/h/' + hub.id,
      login = base + '/auth/sign-in',
      cookie = 'pb_' + hub.id;
    const sessions = new Map<string, Session>();
    const apps = [
      {name: 'malachite', label: 'Malachite', opens: ['md']},
      {name: 'simplicial', label: 'Simplicial', opens: ['psf', 'pst']},
      ...(hub.julix ? [{name: 'julix', label: 'Julix', opens: ['jl']}] : []),
    ];
    const launcher = createLauncherService({id: hub.id, name: hub.name, base, ports: hub.ports, token: hub.token, apps}, hub.launcher);
    const scripts = hub.julix?.files.filter(file => file.toLowerCase().endsWith('.jl')) ?? [];
    // The hub code identifies a person across apps. Each tab contributes its
    // current location. Never accept identity, grants or launch URLs from it.
    function workspace(s: Session, data: URLSearchParams) {
      const id = data.get('window') ?? '';
      const app = data.get('app') ?? '';
      if (!apps.some(a => a.name === app) || !/^[a-f0-9-]{36}$/.test(id)) return;
      const path = data.get('path') || null;
      const now = Date.now();
      const alive = 12000;
      const retain = alive + 120000;
      const visible = (p: string) => {
        if (p.startsWith('/') || p.includes('\\') || p.split('/').some(part => !part || part.startsWith('.'))) return false;
        if (/\.jl$/i.test(p)) return scripts.includes(p);
        return true;
      };
      for (const peer of sessions.values()) for (const [key, w] of peer.windows) if (now - w.seen > retain) peer.windows.delete(key);
      if (data.has('leave')) s.windows.delete(id);
      else {
        if (!s.windows.has(id) && s.windows.size >= 100) return;
        s.windows.set(id, {path: path && visible(path) ? path : null, seen: now});
      }
      const colors = new Map<string, number>();
      const participants = [];
      for (const peer of sessions.values()) {
        colors.set(peer.actor, peer.color);
        const live = [...peer.windows.values()].filter(w => now - w.seen <= alive);
        for (const w of live.length ? live : peer.windows.values())
          participants.push({actor: peer.actor, name: peer.name, documents: [w.path], online: !!live.length, lostAt: w.seen + alive});
      }
      const others = people({actor: s.actor, document: path}, participants, visible);
      return {id: hub.id, name: hub.name, apps, scripts, people: others.map(p => ({...p, color: colors.get(p.actor)}))};
    }
    const intents = new Map<string, {url: string; until: number}>();
    let color = 0,
      failures = 0,
      retry = 0;
    function revoke(key: string, s: Session) {
      sessions.delete(key);
      for (const close of s.close) close();
      for (const port of Object.values(hub.ports)) {
        const request = http.request(
          {
            host,
            port,
            path: '/_paperboat/revoke',
            method: 'POST',
            headers: {'X-Paperboat-Gateway': hub.token, 'Content-Type': 'application/json'},
          },
          r => r.resume(),
        );
        request
          .on('error', () => {})
          .setTimeout(2000, () => request.destroy())
          .end(JSON.stringify({sessionId: s.id}));
      }
    }
    function code() {
      try {
        const raw = hub.readCode()?.trim();
        if (raw && /^[a-z0-9]{5}(?:-?[a-z0-9]{5}){4}$/i.test(raw)) return digest(raw);
      } catch {
        /* A missing code locks the hub. */
      }
    }
    function sweep() {
      const now = Date.now(),
        current = code();
      for (const [key, s] of sessions) if (s.expires <= now || !current || !timingSafeEqual(current, s.code)) revoke(key, s);
      for (const [key, i] of intents) if (i.until <= now) intents.delete(key);
    }
    // The same lookup guards the private listener and each queued Julia request at dispatch.
    hub.julix?.bind(id => {
      sweep();
      for (const s of sessions.values()) {
        if (s.id === id) return {session: s.id, actor: s.actor, name: s.name, color: s.color};
      }
    });
    function lookup(req: IncomingMessage) {
      sweep();
      const key =
        req.headers.cookie
          ?.split(/;\s*/)
          .find(c => c.startsWith(cookie + '='))
          ?.slice(cookie.length + 1) ?? '';
      return {key, s: sessions.get(key)};
    }
    async function handle(req: IncomingMessage, res: ServerResponse, url: URL) {
      const {key, s} = lookup(req);
      const read = req.method === 'GET' || req.method === 'HEAD';
      const attr = '; HttpOnly; SameSite=Lax; Path=' + base + '/' + (expected.protocol === 'https:' ? '; Secure' : '');
      if (url.pathname === base + '/auth/sign-out') {
        if (req.method !== 'POST') return deny(res, 405);
        if (s) revoke(key, s);
        res.setHeader('Set-Cookie', cookie + '=; Max-Age=0' + attr);
        return redirect(res, login);
      }
      if (url.pathname === login && req.method === 'POST') {
        const params = await form(req);
        if (!params) return deny(res, 400);
        const next = params.get('next') ?? '';
        const name = (params.get('name') ?? '')
          .normalize('NFC')
          .replace(/[\p{C}\p{Zl}\p{Zp}<>]/gu, ' ')
          .replace(/\s+/g, ' ')
          .trim();
        const current = code(),
          wait = Math.ceil((retry - Date.now()) / 1000);
        const validName = /[\p{L}\p{N}]/u.test(name) && name.length <= 60;
        if (wait > 0 || !current || !validName || !timingSafeEqual(current, digest(params.get('code') ?? ''))) {
          if (wait <= 0) retry = Date.now() + Math.min(30000, 250 * 2 ** Math.min(7, failures++));
          return sendSignInPage(res, {
            headers: {'referrer-policy': 'same-origin'},
            hubName: hub.name,
            action: login,
            encrypted: expected.protocol === 'https:',
            next: intents.has(next) ? next : undefined,
            displayName: name,
            status: wait > 0 ? 429 : 401,
            retryAfter: Math.max(wait, 0),
            codeError: wait > 0 ? 'Please wait and try again.' : validName ? 'Check your developer code.' : undefined,
            nameError: validName ? undefined : 'Enter your name.',
          });
        }
        failures = retry = 0;
        if (s) revoke(key, s);
        const token = random();
        sessions.set(token, {
          id: random(),
          actor: random(),
          name,
          color: 1 + (color++ % 5),
          windows: new Map(),
          expires: Date.now() + lifetime,
          code: current,
          close: new Set(),
        });
        res.setHeader('Set-Cookie', cookie + '=' + token + attr);
        const target = intents.get(next);
        intents.delete(next);
        return redirect(res, target && target.until > Date.now() ? target.url : base + '/malachite/');
      }
      if (!s) {
        if (!read || (!req.headers.accept?.includes('text/html') && url.pathname !== login)) return deny(res, 401);
        const next = base + '/return/' + random();
        if (intents.size >= 512) intents.delete(intents.keys().next().value!);
        if (url.pathname !== login) intents.set(next, {url: url.pathname + url.search, until: Date.now() + 600000});
        return sendSignInPage(res, {
          headers: {'referrer-policy': 'same-origin'},
          hubName: hub.name,
          action: login,
          next,
          encrypted: expected.protocol === 'https:',
        });
      }
      if (url.pathname === base + '/auth/workspace') {
        if (req.method !== 'POST') return deny(res, 405);
        const data = await form(req);
        if (lookup(req).s !== s) return deny(res, 401);
        const reply = data && workspace(s, data);
        if (!reply) return deny(res, 400);
        res.writeHead(200, {'content-type': 'application/json'}).end(JSON.stringify(reply));
        return;
      }
      if (url.pathname === base + '/auth/session' && read) {
        sendJson(res, 200, {actor: s.actor, name: s.name, color: s.color});
        return;
      }
      if (url.pathname.startsWith(base + '/api/launcher/')) {
        const sub = url.pathname.slice((base + '/api/launcher').length);
        const sessionHeaders = {
          'X-Paperboat-Session-Id': s.id,
          'X-Paperboat-Person-Id': s.actor,
          'X-Paperboat-Person-Name': encodeURIComponent(s.name),
          'X-Paperboat-Person-Color': String(s.color),
        };
        if (sub === '/health' && read) {
          sendJson(res, 200, {
            ok: true,
            connectivity: 'available',
            hub: {id: hub.id, name: hub.name},
            actor: s.actor,
            name: s.name,
          });
          return;
        }
        if (sub === '/overview' && read) {
          sendJson(res, 200, await launcher.overview(sessionHeaders));
          return;
        }
        if (sub === '/apps' && read) {
          sendJson(res, 200, await launcher.apps());
          return;
        }
        if (sub === '/stations' && read) {
          sendJson(res, 200, await launcher.stations());
          return;
        }
        if (sub === '/packages' && read) {
          sendJson(res, 200, await launcher.packages());
          return;
        }
        if (sub === '/runtimes' && read) {
          sendJson(res, 200, await launcher.runtimes());
          return;
        }
        if (sub === '/console/commands' && read) {
          sendJson(res, 200, await launcher.consoleCommands());
          return;
        }
        if (sub === '/console/exec') {
          if (req.method !== 'POST') return deny(res, 405);
          const body = await jsonBody(req);
          if (lookup(req).s !== s) return deny(res, 401);
          if (body === undefined) return deny(res, 400);
          const out = await launcher.consoleExec(body);
          if (!out.ok) {
            sendJson(res, out.status, {error: out.error});
            return;
          }
          sendJson(res, 200, {argv: out.argv, result: out.result});
          return;
        }
        return deny(res, 404);
      }
      if ([base, base + '/', login].includes(url.pathname)) return redirect(res, base + '/malachite/');
      const match = /^\/(malachite|simplicial|julix)(\/.*)?$/.exec(url.pathname.slice(base.length));
      if (!match) return deny(res, 404);
      const app = match[1] as App | 'julix',
        mount = base + '/' + app;
      const port = app === 'julix' ? hub.julix?.port : hub.ports[app];
      if (!port) return deny(res, 404);
      if (!match[2]) return redirect(res, mount + '/' + url.search);
      const path = match[2];
      if (path.startsWith('//') || decodeURIComponent(path).startsWith('/_paperboat/')) return deny(res);
      const headers = pick(req.headers, [
        'content-type',
        'content-length',
        'accept',
        'range',
        'x-paperboat-page',
        'x-paperboat-server',
        'if-none-match',
      ]);
      Object.assign(headers, {
        'X-Paperboat-Station': String(hub.station ?? ''),
        'X-Paperboat-Gateway': hub.token,
        'X-Paperboat-Hub-Id': hub.id,
        'X-Paperboat-Hub-Name': encodeURIComponent(hub.name),
        'X-Paperboat-Base': mount,
        'X-Paperboat-Hub-Base': base,
        'X-Paperboat-Session-Id': s.id,
        'X-Paperboat-Person-Id': s.actor,
        'X-Paperboat-Person-Name': encodeURIComponent(s.name),
        'X-Paperboat-Person-Color': String(s.color),
      });
      if (app === 'julix') {
        headers['X-Paperboat-Gateway'] = hub.julix!.token;
        headers.Origin = 'http://' + host + ':' + port;
      }
      const upstream = http.request({host, port, method: req.method, path: path + url.search, headers}, r => {
        res.writeHead(
          r.statusCode ?? 502,
          pick(r.headers, [
            'content-type',
            'content-length',
            'content-encoding',
            'content-range',
            'content-disposition',
            'content-security-policy',
            'x-paperboat-msg',
            'x-paperboat-server',
            'x-frame-options',
          ]),
        );
        r.on('error', () => res.destroy()).pipe(res);
      });
      const stop = () => {
        upstream.destroy();
        res.destroy();
      };
      s.close.add(stop);
      res.once('close', () => {
        s.close.delete(stop);
        upstream.destroy();
      });
      upstream.on('error', () => deny(res, 502));
      req.pipe(upstream);
    }
    function upgrade(req: IncomingMessage, socket: Duplex, head: Buffer) {
      const {s} = lookup(req);
      if (!s || req.method !== 'GET' || req.headers.upgrade?.toLowerCase() !== 'websocket') return socket.destroy();
      // The window already has an authenticated event stream. Malachite checks it
      // against this session before accepting the upgrade or delivering edits.
      const mount = base + '/malachite';
      const edit = req.url?.startsWith(mount + '/') ? req.url.slice(mount.length) : '';
      const note = /^\/api\/live\/socket\?window=[\w-]{8,64}$/.test(edit);
      const script = hub.julix && req.url?.startsWith(base + '/julix/') ? req.url.slice((base + '/julix').length) : '';
      const julix = /^\/socket\?window=[a-f0-9-]{36}$/.test(script) ? hub.julix : undefined;
      if (!note && !julix && (!hub.station || req.url !== base + '/simplicial/ws/station/' + hub.station)) return socket.destroy();
      const request = http.request({
        host,
        port: note ? hub.ports.malachite : (julix?.port ?? hub.station),
        path: note ? edit : julix ? script : '/',
        headers: {
          ...pick(req.headers, ['sec-websocket-key', 'sec-websocket-version', 'sec-websocket-protocol']),
          Connection: 'Upgrade',
          Upgrade: 'websocket',
          ...(julix ? {Origin: 'http://' + host + ':' + julix.port} : {}),
          ...(note || julix
            ? {'X-Paperboat-Gateway': julix?.token ?? hub.token, 'X-Paperboat-Hub-Id': hub.id, 'X-Paperboat-Session-Id': s.id}
            : {'X-Paperboat-Station-Token': hub.token, Origin: 'http://127.0.0.1:' + hub.station}),
        },
      });
      const stop = () => {
        socket.destroy();
        request.destroy();
      };
      s.close.add(stop);
      socket.on('error', stop).once('close', () => {
        s.close.delete(stop);
        request.destroy();
      });
      request.once('upgrade', (r, up, extra) => {
        if (socket.destroyed || r.statusCode !== 101) return up.destroy();
        socket.once('close', () => up.destroy());
        up.once('close', stop).on('error', stop);
        socket.write(
          'HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: ' +
            r.headers['sec-websocket-accept'] +
            '\r\n\r\n',
        );
        if (extra.length) socket.write(extra);
        if (head.length) up.write(head);
        socket.pipe(up).pipe(socket);
      });
      request.once('error', stop).once('response', stop).end();
    }
    return {handle, sweep, upgrade};
  }
  function route(req: IncomingMessage) {
    if (req.headers.host !== expected.host || !req.url?.startsWith('/h/') || req.url.includes('\\')) return;
    if (
      (req.headers.origin !== undefined || (req.method !== 'GET' && req.method !== 'HEAD') || req.headers.upgrade) &&
      req.headers.origin !== origin
    )
      return;
    const url = new URL(req.url, origin);
    if (url.pathname !== req.url.split('?')[0]) return;
    return contexts.get(url.pathname.split('/')[2]);
  }
  const server = http.createServer((req, res) => {
    res.setHeader('Cache-Control', 'no-store');
    res.setHeader('Referrer-Policy', 'same-origin');
    res.setHeader('X-Content-Type-Options', 'nosniff');
    try {
      const hub = route(req);
      if (!hub) return deny(res);
      hub.handle(req, res, new URL(req.url!, origin)).catch(() => deny(res, 400));
    } catch {
      deny(res, 400);
    }
  });
  server.on('upgrade', (req, socket, head) => {
    try {
      const hub = route(req);
      if (!hub) return socket.destroy();
      hub.upgrade(req, socket, head);
    } catch {
      socket.destroy();
    }
  });
  const timer = setInterval(() => {
    for (const h of contexts.values()) h.sweep();
  }, 1000).unref();
  server.once('close', () => clearInterval(timer));
  return server;
}
