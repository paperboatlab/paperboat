import http, {type IncomingMessage, type ServerResponse} from 'node:http';
import type {Duplex} from 'node:stream';
import {randomBytes, timingSafeEqual, createHash} from 'node:crypto';
import {sendSignInPage} from '@paperboatlab/ui/sign-in-server';

import {people} from '@paperboatlab/collab/presence';
import {listPackages, runningStations, type PackageStation, type StationMetadata} from './station.ts';
import {StationStartError, type StationLifecycle} from './station-lifecycle.ts';
import type {Julix} from './julix.ts';
import type {Articula} from './articula.ts';
import {ListUnread} from './guest.ts';
import {createLauncherService, type LauncherProvider} from './launcher.ts';

type App = 'malachite' | 'simplicial';
export type Hub = {
  id: string;
  name: string;
  token: string;
  ports: Record<App, number>;
  // The scratchpad is the default station, never a host-discovered station.
  station?: number;
  packages?: PackageStation[];
  stations?: StationLifecycle;
  julix?: Julix;
  articula?: Articula;
  launcher?: LauncherProvider;
  readCode: () => string | null;
  /** Who shares it, by name (`author` below). */
  author?: string;
};
type Session = {
  id: string;
  actor: string;
  name: string;
  color: number;
  windows: Map<string, {path: string | null; seen: number}>;
  expires: number;
  code: Buffer;
  visiblePackages: Map<string, StationMetadata>;
  close: Set<() => void>;
};
const random = () => randomBytes(32).toString('hex');
const digest = (s: string) => createHash('sha256').update(s.replace(/[\s-]/g, '').toLowerCase()).digest();
const host = '127.0.0.1';
// A connection of its own for every request, socket and sign-out: Simplicial's servers answer one request on a
// connection and close it without saying so, and what Node's agent kept for the next one was lost on it.
const agent = false;
const week = 7 * 86400_000;
const pendingStationLeaseMs = 60_000;
function pick(headers: http.IncomingHttpHeaders, keys: string[]) {
  const clean: http.OutgoingHttpHeaders = {};
  for (const key of keys) if (headers[key] !== undefined) clean[key] = headers[key];
  return clean;
}
// Whose request or socket this is, as the servers behind the gateway hear it; a browser's own such headers never pass.
const person = (s: Session) => ({
  'X-Paperboat-Session-Id': s.id,
  'X-Paperboat-Person-Id': s.actor,
  'X-Paperboat-Person-Name': encodeURIComponent(s.name),
  'X-Paperboat-Person-Color': String(s.color),
});
// What the app servers of the user who shares pass on from their pages: the live editing, and nothing else.
const post = (at: string) => `POST ${at}(join|steps|save|keep|here|leave)`;
const passed = {
  malachite: RegExp(`^(${post('/api/live/')}|GET /events|GET /api/live/socket)$`),
  simplicial: /^POST \/__paperboat\/hub\/(live|presence)$/,
  julix: RegExp(`^(${post('/')}|GET /events|GET /socket)$`),
  articula: RegExp(`^(${post('/live/')}|GET /live/(events|socket))$`),
};
/** A name as typed, on one line, without what doesn't show or turns text around. */
const plainName = (typed: string) =>
  typed
    .normalize('NFC')
    .replace(/[\p{C}\p{Zl}\p{Zp}<>]/gu, ' ')
    .replace(/\s+/g, ' ')
    .trim();
const validName = (name: string) => /[\p{L}\p{N}]/u.test(name) && name.length <= 60;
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
      ...(hub.articula ? [hub.articula.port] : []),
      ...(hub.packages ?? []).map(packageStation => packageStation.port),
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
    // The windows of the user who shares, in the apps on this computer. They come through the share's own socket, which
    // nobody else can open (main.ts), so they have no code. A guest's id is random: none is `host`.
    const author: Session = {
      id: random(),
      actor: 'host',
      name: [plainName(hub.author ?? '')].find(validName) ?? 'Host',
      color: 5, // the last that a guest gets
      windows: new Map(),
      expires: Infinity,
      code: Buffer.alloc(0),
      visiblePackages: new Map(),
      close: new Set(),
    };
    const everyone = () => [author, ...sessions.values()];
    const packageConnections = new Map<PackageStation, Set<() => void>>();
    const pendingRoutes = new Map<PackageStation, Map<string, number>>();
    const startingRoutes = new Map<string, number>();
    const apps = [
      {name: 'malachite', label: 'Malachite', opens: ['md']},
      {name: 'simplicial', label: 'Simplicial', opens: ['psf', 'pst']},
      ...(hub.julix ? [{name: 'julix', label: 'Julix', opens: ['jl']}] : []),
      ...(hub.articula ? [{name: 'articula', label: 'Articula', opens: ['mo', 'fmu']}] : []),
    ];
    const launcher = createLauncherService({id: hub.id, name: hub.name, base, ports: hub.ports, token: hub.token, apps}, hub.launcher);
    const packageStations = () => [...(hub.packages ?? []), ...(hub.stations?.activeStations() ?? [])];
    function reserveStart(path: string, delta: number) {
      const count = (startingRoutes.get(path) ?? 0) + delta;
      if (count > 0) startingRoutes.set(path, count);
      else startingRoutes.delete(path);
    }
    function clearPendingRoute(station: PackageStation, session: string) {
      const pending = pendingRoutes.get(station);
      pending?.delete(session);
      if (!pending?.size) pendingRoutes.delete(station);
    }
    function clearPendingSession(session: string) {
      for (const [station, pending] of pendingRoutes) {
        pending.delete(session);
        if (!pending.size) pendingRoutes.delete(station);
      }
    }
    function addPendingRoute(station: PackageStation, session: string) {
      const pending = pendingRoutes.get(station) ?? new Map<string, number>();
      pending.set(session, Date.now() + pendingStationLeaseMs);
      pendingRoutes.set(station, pending);
    }
    // Every Run belongs to an open station WebSocket session. Treat both those sockets and a just-returned start port
    // as occupied so capacity eviction cannot stop another user's station or race its connection.
    function stationOccupied(station: PackageStation) {
      if ((packageConnections.get(station)?.size ?? 0) > 0 || (startingRoutes.get(station.path) ?? 0) > 0) return true;
      const pending = pendingRoutes.get(station);
      if (!pending) return false;
      const now = Date.now();
      for (const [session, expires] of pending) if (expires <= now) pending.delete(session);
      if (!pending.size) pendingRoutes.delete(station);
      return pending.size > 0;
    }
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
      const scripts = hub.julix?.scripts() ?? [];
      const visible = (p: string) => {
        if (p.startsWith('/') || p.includes('\\') || p.split('/').some(part => !part || part.startsWith('.'))) return false;
        if (/\.jl$/i.test(p)) return scripts.includes(p);
        return true;
      };
      for (const peer of everyone()) for (const [key, w] of peer.windows) if (now - w.seen > retain) peer.windows.delete(key);
      if (data.has('leave')) s.windows.delete(id);
      else {
        if (!s.windows.has(id) && s.windows.size >= 100) return;
        s.windows.set(id, {path: path && visible(path) ? path : null, seen: now});
      }
      const colors = new Map<string, number>();
      const participants = [];
      for (const peer of everyone()) {
        colors.set(peer.actor, peer.color);
        const live = [...peer.windows.values()].filter(w => now - w.seen <= alive);
        for (const w of live.length ? live : peer.windows.values())
          participants.push({actor: peer.actor, name: peer.name, documents: [w.path], online: !!live.length, lostAt: w.seen + alive});
      }
      const others = people({actor: s.actor, document: path}, participants, visible);
      return {id: hub.id, name: hub.name, apps, scripts, people: others.map(p => ({...p, color: colors.get(p.actor)}))};
    }
    async function tellWorkspace(req: IncomingMessage, res: ServerResponse, s: Session, signedIn: () => boolean) {
      if (req.method !== 'POST') return deny(res, 405);
      const data = await form(req);
      if (!signedIn()) return deny(res, 401);
      const reply = data && workspace(s, data);
      if (!reply) return deny(res, 400);
      sendJson(res, 200, reply);
    }
    const intents = new Map<string, {url: string; until: number}>();
    let color = 0,
      failures = 0,
      retry = 0;
    function revoke(key: string, s: Session) {
      sessions.delete(key);
      clearPendingSession(s.id);
      for (const close of s.close) close();
      // A closed socket may only be a lost network: the apps' servers and the stations are told this session is over.
      const tell = (port: number, proof: http.OutgoingHttpHeaders) => {
        const request = http.request(
          {agent, host, port, path: '/_paperboat/revoke', method: 'POST', headers: {...proof, 'Content-Type': 'application/json'}},
          r => r.resume(),
        );
        request
          .on('error', () => {})
          .setTimeout(2000, () => request.destroy())
          .end(JSON.stringify({sessionId: s.id}));
      };
      for (const port of Object.values(hub.ports)) tell(port, {'X-Paperboat-Gateway': hub.token});
      if (hub.station !== undefined) tell(hub.station, {'X-Paperboat-Station-Token': hub.token});
      for (const station of packageStations()) tell(station.port, {'X-Paperboat-Station-Token': station.token});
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
      hub.stations?.sweep();
      for (const [station, pending] of pendingRoutes) {
        if (!station.current()) {
          pendingRoutes.delete(station);
          continue;
        }
        for (const [session, expires] of pending) if (expires <= now) pending.delete(session);
        if (!pending.size) pendingRoutes.delete(station);
      }
      for (const [packageStation, close] of packageConnections) {
        if (packageStation.current()) continue;
        for (const stop of [...close]) stop();
      }
    }
    // The apps that bring their own server. The same lookup guards their private listeners and each request they queue.
    const own = {julix: hub.julix, articula: hub.articula};
    for (const app of Object.values(own))
      app?.bind(id => {
        sweep();
        for (const s of everyone()) {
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
        const name = plainName(params.get('name') ?? '');
        const current = code(),
          wait = Math.ceil((retry - Date.now()) / 1000);
        if (wait > 0 || !current || !validName(name) || !timingSafeEqual(current, digest(params.get('code') ?? ''))) {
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
            codeError: wait > 0 ? 'Please wait and try again.' : validName(name) ? 'Check your developer code.' : undefined,
            nameError: validName(name) ? undefined : 'Enter your name.',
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
          visiblePackages: new Map(),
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
        return tellWorkspace(req, res, s, () => lookup(req).s === s);
      }
      if (url.pathname === base + '/auth/session' && read) {
        sendJson(res, 200, {actor: s.actor, name: s.name, color: s.color});
        return;
      }
      if (url.pathname.startsWith(base + '/api/launcher/')) {
        const sub = url.pathname.slice((base + '/api/launcher').length);
        const sessionHeaders = person(s);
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
        if (sub === '/list' && read) {
          sendJson(res, 200, await launcher.list());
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
      await forward(req, res, url, s);
    }
    async function forward(req: IncomingMessage, res: ServerResponse, url: URL, s: Session) {
      const match = /^\/(malachite|simplicial|julix|articula)(\/.*)?$/.exec(url.pathname.slice(base.length));
      if (!match) return deny(res, 404);
      const app = match[1] as App | keyof typeof own,
        mount = base + '/' + app;
      const mounted = app === 'julix' || app === 'articula' ? own[app] : undefined;
      const port = app === 'julix' || app === 'articula' ? mounted?.port : hub.ports[app];
      if (!port) return deny(res, 404);
      if (!match[2]) return redirect(res, mount + '/' + url.search);
      const path = match[2];
      if (path.startsWith('//') || decodeURIComponent(path).startsWith('/_paperboat/')) return deny(res);
      // Articula's own server holds the writer through /_hold, on the port its pages are served from.
      if (app === 'articula' && decodeURIComponent(path).startsWith('/_hold')) return deny(res);
      const packages = app === 'simplicial' ? (hub.packages ?? []) : [];
      if (app === 'simplicial' && path === '/__paperboat/stations') {
        if (req.method !== 'GET') return deny(res, 405);
        res
          .writeHead(200, {'content-type': 'application/json'})
          .end(JSON.stringify(runningStations(hub.station, packages, hub.stations?.activeStations())));
        return;
      }
      // The client uses start to switch pages. Resolve an exact current binding only.
      if (app === 'simplicial' && path === '/__paperboat/station/start') {
        const q = url.searchParams;
        const selectedPath = q.get('path');
        const validQuery =
          (q.size === 2 && q.has('hub') && q.has('path')) || (q.size === 3 && q.has('hub') && q.has('path') && q.has('sha256'));
        if (req.method !== 'POST' || req.headers['x-paperboat-page'] !== '1' || !validQuery || q.get('hub') !== hub.id || !selectedPath)
          return deny(res);
        const resolved = s.visiblePackages.get(selectedPath);
        if (!resolved) return deny(res);
        const requestedDigest = q.get('sha256') ?? resolved.sha256;
        if (!/^[a-f0-9]{64}$/.test(requestedDigest) || requestedDigest !== resolved.sha256) return deny(res, 409);
        const selected = packages.find(packageStation => packageStation.path === selectedPath && packageStation.current());
        if (selected) {
          if (selected.metadata.sha256 !== requestedDigest) return deny(res, 409);
          res.writeHead(200, {'content-type': 'application/json'}).end(JSON.stringify({port: selected.port}));
          return;
        }
        if (!hub.stations) return deny(res);
        reserveStart(selectedPath, 1);
        try {
          const started = await hub.stations.start(selectedPath, requestedDigest, stationOccupied);
          if (lookup(req).s !== s) return deny(res, 401);
          addPendingRoute(started, s.id);
          res.writeHead(200, {'content-type': 'application/json'}).end(JSON.stringify({port: started.port}));
        } catch (error) {
          deny(res, error instanceof StationStartError ? error.status : 503);
        } finally {
          reserveStart(selectedPath, -1);
        }
        return;
      }
      const requestedStations = app === 'simplicial' ? url.searchParams.getAll('station') : [];
      if (requestedStations.length > 1) return deny(res);
      let selected: PackageStation | undefined;
      let stationPort = hub.station;
      const allPackages = [...packages, ...(app === 'simplicial' ? (hub.stations?.activeStations() ?? []) : [])];
      if (requestedStations.length) {
        const address = requestedStations[0];
        if (hub.station !== undefined && address === mount + '/ws/station/' + hub.station) {
          stationPort = hub.station;
        } else {
          selected = allPackages.find(packageStation => address === mount + '/ws/station/' + packageStation.port);
          if (!selected || !selected.current()) return deny(res);
          stationPort = selected.port;
        }
      }
      const headers = pick(req.headers, [
        'content-type',
        'content-length',
        'accept',
        'range',
        'x-paperboat-page',
        'x-paperboat-server',
        'if-none-match',
        // what a write to the pbr service carries (docs/pbr/api.md 1)
        'if-match',
        'paperboat-pbr',
      ]);
      Object.assign(headers, {
        'X-Paperboat-Station': String(stationPort ?? ''),
        'X-Paperboat-Gateway': hub.token,
        'X-Paperboat-Hub-Id': hub.id,
        'X-Paperboat-Hub-Name': encodeURIComponent(hub.name),
        'X-Paperboat-Base': mount,
        'X-Paperboat-Hub-Base': base,
        ...person(s),
      });
      if (mounted) {
        headers['X-Paperboat-Gateway'] = mounted.token;
        headers.Origin = 'http://' + host + ':' + port;
      }
      const upstream = http.request({agent, host, port, method: req.method, path: path + url.search, headers}, r => {
        if (app === 'simplicial' && path === '/__paperboat/hub/files' && req.method === 'GET' && r.statusCode === 200) {
          void listPackages(r, res, packages, hub.stations)
            .then(visible => {
              if (lookup(req).s === s) s.visiblePackages = visible;
            })
            .catch(() => deny(res, 502));
          return;
        }
        const answer = pick(r.headers, [
          'content-type',
          'content-length',
          'content-encoding',
          'content-range',
          'content-disposition',
          'content-security-policy',
          'x-paperboat-msg',
          'x-paperboat-server',
          'x-frame-options',
          'etag',
          'trailer',
        ]);
        // A trailer goes only after a body in chunks. Node throws on one said for any other answer, and here nothing
        // would catch it: a HEAD, or an HTTP/1.0 client (what nginx is to the servers behind it), would end the share.
        if (req.method === 'HEAD' || req.httpVersion !== '1.1' || !r.headers['transfer-encoding']) delete answer.trailer;
        res.writeHead(r.statusCode ?? 502, answer);
        // A trailer (the hash a pbr data stream ends with) follows the body. An answer cut upstream stays cut here,
        // never ended as if whole.
        r.on('aborted', () => res.destroy())
          .on('error', () => res.destroy())
          .on('end', () => {
            if (r.errored || r.aborted) return res.destroy();
            if (Object.keys(r.trailers).length) res.addTrailers(r.trailers as Record<string, string>);
            res.end();
          })
          .pipe(res, {end: false});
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
      if (!s) return socket.destroy();
      forwardSocket(req, socket, head, s);
    }
    function forwardSocket(req: IncomingMessage, socket: Duplex, head: Buffer, s: Session) {
      if (req.method !== 'GET' || req.headers.upgrade?.toLowerCase() !== 'websocket') return socket.destroy();
      // The window already has an authenticated event stream. Malachite checks it
      // against this session before accepting the upgrade or delivering edits.
      const mount = base + '/malachite';
      const edit = req.url?.startsWith(mount + '/') ? req.url.slice(mount.length) : '';
      const note = /^\/api\/live\/socket\?window=[\w-]{8,64}$/.test(edit);
      const within = (name: keyof typeof own) =>
        own[name] && req.url?.startsWith(base + '/' + name + '/') ? req.url.slice((base + '/' + name).length) : '';
      const script = within('julix'),
        model = within('articula');
      const mounted = /^\/socket\?window=[a-f0-9-]{36}$/.test(script)
        ? own.julix
        : model === '/' || /^\/live\/socket\?window=[a-f0-9-]{36}$/.test(model)
          ? own.articula
          : undefined;
      const prefix = base + '/simplicial/ws/station/';
      const packaged = packageStations().find(packageStation => req.url === prefix + packageStation.port);
      const scratchpad = hub.station !== undefined && req.url === prefix + hub.station;
      const station = packaged?.port ?? (scratchpad ? hub.station : undefined);
      if (!note && !mounted && (!station || (packaged && !packaged.current()))) return socket.destroy();
      if (packaged) {
        clearPendingRoute(packaged, s.id);
        hub.stations?.touch(packaged);
      }
      const request = http.request({
        agent,
        host,
        port: note ? hub.ports.malachite : (mounted?.port ?? station),
        path: note ? edit : mounted ? script || model : '/',
        headers: {
          ...pick(req.headers, ['sec-websocket-key', 'sec-websocket-version', 'sec-websocket-protocol']),
          Connection: 'Upgrade',
          Upgrade: 'websocket',
          ...(mounted ? {Origin: 'http://' + host + ':' + mounted.port} : {}),
          ...(note || mounted
            ? {'X-Paperboat-Gateway': mounted?.token ?? hub.token, 'X-Paperboat-Hub-Id': hub.id, 'X-Paperboat-Session-Id': s.id}
            : {'X-Paperboat-Station-Token': packaged?.token ?? hub.token, ...person(s), Origin: 'http://127.0.0.1:' + station}),
        },
      });
      let stopped = false;
      const stop = () => {
        if (stopped) return;
        stopped = true;
        socket.destroy();
        request.destroy();
        if (packaged) {
          const close = packageConnections.get(packaged);
          close?.delete(stop);
          if (!close?.size) packageConnections.delete(packaged);
        }
      };
      s.close.add(stop);
      if (packaged) {
        const close = packageConnections.get(packaged) ?? new Set<() => void>();
        close.add(stop);
        packageConnections.set(packaged, close);
      }
      socket.on('error', stop).once('close', () => {
        s.close.delete(stop);
        stop();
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
    // The share's own socket: a request there is for `/<app>/<route>`, as a guest's is under the hub's address.
    const passes = (req: IncomingMessage) => {
      const [, app, route] = /^\/([a-z]+)(\/[^?]*)/.exec(req.url ?? '') ?? [];
      return Object.hasOwn(passed, app) && passed[app as keyof typeof passed].test(req.method + ' ' + route);
    };
    const door = {
      request(req: IncomingMessage, res: ServerResponse) {
        const answered =
          req.url === '/auth/workspace'
            ? tellWorkspace(req, res, author, () => true)
            : passes(req)
              ? forward(req, res, new URL(base + req.url, origin), author)
              : deny(res, 404);
        answered?.catch(() => deny(res, 400));
      },
      upgrade(req: IncomingMessage, socket: Duplex, head: Buffer) {
        if (!passes(req)) return socket.destroy();
        req.url = base + req.url;
        forwardSocket(req, socket, head, author);
      },
    };
    return {handle, sweep, upgrade, door};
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
      hub
        .handle(req, res, new URL(req.url!, origin))
        .catch(e => (e instanceof ListUnread ? sendJson(res, 502, {error: e.message}) : deny(res, 400)));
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
  /** What `openDoor` (paperboat-collab's share.ts) hands on for a hub. */
  const door = (id: string) => contexts.get(id)!.door;
  return Object.assign(server, {door});
}
