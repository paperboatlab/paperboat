import http, {type IncomingMessage, type ServerResponse} from 'node:http';
import type {Duplex} from 'node:stream';
import {randomBytes, timingSafeEqual, createHash} from 'node:crypto';
import {setTimeout as delay} from 'node:timers/promises';
import {fileURLToPath} from 'node:url';
import {hubGoneWords} from '@paperboatlab/ui/gone-words';
import {sendSignInPage, sendSignInStatusPage} from '@paperboatlab/ui/sign-in-server';

import {people} from '@paperboatlab/collab/presence';
import {say} from './say.ts';
import {listPackages, runningStations, type PackageStation, type StationMetadata} from './station.ts';
import {StationStartError, type StationLifecycle} from './station-lifecycle.ts';
import type {Julix} from './julix.ts';
import type {Articula} from './articula.ts';
import {ListUnread} from './guest.ts';
import {createLauncherService, type LauncherProvider} from './launcher.ts';
import {digest, IDLE, personName, PeopleUnwritten, type May, type Person, type PeopleStore} from './people.ts';
import {olderApps, type AppName, type Older} from './older.ts';
import {
  linkRequests,
  LINKS,
  memberRequest,
  sendJson,
  via,
  wrongCodes,
  type LinkHub,
  type MemberHub,
  type Place,
  type Make,
} from './join.ts';
import {sendNotInPage, sendSignedOutPage, type Way} from './signed-out.ts';
import {pageFiles, sendPageFile} from './page.ts';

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
  /**
   * The developer code, of a share that has one: whoever knows it comes in as a guest. Left out, there is no way in but a
   * link, and the hub answers whoever is not in it as a hub that is not there.
   */
  readCode?: () => string | null;
  /** Who shares it, by name (`author` below). */
  author?: string;
  /** Who belongs to the hub. */
  people: PeopleStore;
  /**
   * The share may give the right to run code. Without it nobody has it, whatever People says: a read-only example, or
   * today's share without `--run-code`.
   */
  runCode?: boolean;
  /** Who comes in with the developer code has that right from the start (`--run-code`); links say their own. */
  codeRuns?: boolean;
  /** The apps that don't know each person's right. */
  older?: Older[];
  /** True while nobody may come in: the folder is not this hub any more. */
  locked?: () => boolean;
};
/** A session in use: what the apps know it by, and what it has open. Who it is, the store says. */
type Session = {
  id: string;
  /** Of its token; none for the host's own window. */
  hash: string;
  windows: Map<string, {app: string; path: string | null; seen: number}>;
  visiblePackages: Map<string, StationMetadata>;
  close: Set<() => void>;
  /** The right that what it has open was opened under. */
  may: May;
  /** The apps that have not heard of `may` since it changed, by port, and whether one is being told now. */
  untold: Map<number, boolean>;
};
type Who = {actor: string; name: string; color: number; role: Person['role']; may: May};
const random = () => randomBytes(32).toString('hex');
const codeBytes = (s: string) => createHash('sha256').update(s.replace(/[\s-]/g, '').toLowerCase()).digest();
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
// What the app servers of the user who shares pass on from their pages: the live editing, and nothing else. `moved`:
// Articula's server says that it renamed, moved or trashed a file, so that the live copy goes with it; Articula checks
// that the paths are the hub's, and takes it from the host alone.
const post = (at: string) => `POST ${at}(join|steps|save|keep|here|leave)`;
// The event streams of the apps' pages, by their address below the app's. A page reads one over a socket (the kit's
// eventSocket), which holds none of the six connections its browser has to the hub's address.
const streams = {
  malachite: /^\/(events|__paperboat\/pbr\/events)$/,
  simplicial: /^\/__paperboat\/pbr\/events$/,
  julix: /^\/(events|api\/events|__paperboat\/pbr\/events)$/,
  articula: /^\/(live\/events|__paperboat\/pbr\/events)$/,
};
const passed = {
  malachite: RegExp(`^(${post('/api/live/')}|GET /events|GET /api/live/socket)$`),
  simplicial: /^POST \/__paperboat\/hub\/(live|presence)$/,
  julix: RegExp(`^(${post('/')}|GET /events|GET /socket)$`),
  articula: RegExp(`^(${post('/live/')}|POST /live/moved|GET /live/(events|socket))$`),
};
function redirect(res: ServerResponse, location: string) {
  res.writeHead(303, {location}).end();
}
function deny(res: ServerResponse, status = 403) {
  if (res.headersSent) res.destroy();
  else res.writeHead(status).end();
}
/**
 * What somebody who isn't signed in hears, the same on a request, a stream and a socket: who took them out, to a browser
 * that was in this hub, and else nothing.
 */
type Refusal = {gone?: {by: string}};
/** No sign-in, and no code to ask for: a browser that asks for a page reads how to come in; anything else hears no. */
function turnAway(req: IncomingMessage, res: ServerResponse) {
  if ((req.method === 'GET' || req.method === 'HEAD') && req.headers.accept?.includes('text/html')) sendNotInPage(res);
  else sendJson(res, 401, {});
}
/** The token in the request's cookie for the hub `id`; `''` when there is none. */
function tokenOf(req: IncomingMessage, id: string) {
  const name = 'pb_' + id + '=';
  return (
    req.headers.cookie
      ?.split(/;\s*/)
      .find(c => c.startsWith(name))
      ?.slice(name.length) ?? ''
  );
}
/**
 * The hub can't be reached just now: it is being stopped, or what serves it is ending. A page that is signed in hears
 * this and never a no, which tells it that its sign-in is over.
 */
function notNow(req: IncomingMessage, res: ServerResponse) {
  if (res.headersSent) return void res.destroy();
  const accept = req.headers.accept ?? '';
  // The kit's eventSocket asks this way about a stream whose socket failed, and gives it up for good unless it hears 426.
  if (accept.includes('text/event-stream')) return void res.writeHead(426, {upgrade: 'websocket'}).end();
  // the words of the kit's invitation pages; the browser asks again by itself
  if (req.method === 'GET' && accept.includes('text/html'))
    return sendSignInStatusPage(res, {
      message: "This hub isn't reachable right now. Try again in a moment.",
      headers: {refresh: '5'},
    });
  res.writeHead(503, {'retry-after': '5'}).end();
}
/**
 * A socket is refused as a request is, with the same JSON as its reason and 4000 plus the status as its close code (the
 * kit's eventSocket reads that). The handshake is answered first: a page hears nothing of one that was refused.
 */
function refuseSocket(req: IncomingMessage, socket: Duplex, why: Refusal) {
  const key = req.headers['sec-websocket-key'];
  if (req.method !== 'GET' || req.headers.upgrade?.toLowerCase() !== 'websocket' || !key) return socket.destroy();
  // a close frame's reason has 123 bytes at most: of a long name, the end is left out
  const by = why.gone && [...why.gone.by];
  let reason = JSON.stringify(why);
  while (by?.length && Buffer.byteLength(reason) > 123) {
    by.pop();
    reason = JSON.stringify({gone: {by: by.join('')}});
  }
  const protocol = req.headers['sec-websocket-protocol']?.split(',')[0].trim();
  const late = setTimeout(() => socket.destroy(), 2000).unref();
  socket
    .on('error', () => socket.destroy())
    .once('close', () => clearTimeout(late))
    .resume();
  socket.write(
    'HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Accept: ' +
      createHash('sha1')
        .update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11')
        .digest('base64') +
      (protocol ? '\r\nSec-WebSocket-Protocol: ' + protocol : '') +
      '\r\n\r\n',
  );
  // 4401
  socket.end(Buffer.concat([Buffer.from([0x88, 2 + Buffer.byteLength(reason), 0x11, 0x31]), Buffer.from(reason)]));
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
async function form(req: IncomingMessage) {
  if (req.headers['content-type']?.split(';')[0] !== 'application/x-www-form-urlencoded') return;
  let body = '';
  for await (const part of req) {
    body += part;
    if (body.length > 4096) return;
  }
  return new URLSearchParams(body);
}
/** How long a request waits for a hub that is on its way. */
const COMING = 60_000;
export function gateway(
  hubs: Hub[],
  origin: string,
  // `starting`: how long a request waits for an app that is being started again. `away`: whether a link's code is good
  // for a hub that is shared and not among these yet. `unserved`: whether a hub that is not among these is shared here
  // all the same, about to be served (`starting`) or not for now (`failed`). `kept`: whether a hub that is not among
  // these, one that was stopped say, keeps the sign-in of this hash. `page`: the folder of the hub's page as it was
  // built. `make`: makes a hub for the host of one of them (make.ts)
  {
    lifetime = week,
    starting = 20_000,
    away = () => false,
    unserved = () => undefined,
    kept = () => false,
    page = fileURLToPath(new URL('page/', import.meta.url)),
    make,
  }: {
    lifetime?: number;
    starting?: number;
    away?: (code: string) => boolean;
    unserved?: (id: string) => 'starting' | 'failed' | undefined;
    kept?: (id: string, hash: string) => boolean;
    page?: string;
    make?: Make;
  } = {},
) {
  const files = pageFiles(page);
  const expected = new URL(origin);
  if (expected.origin !== origin) throw Error('Expected an exact origin');
  // Whether the sign-in page may leave unsaid that the connection isn't encrypted. A request to 127.0.0.1 crosses no
  // network as it is: what brings somebody else's browser here is their tunnel, which SSH encrypts.
  const encrypted = expected.protocol === 'https:' || expected.hostname === '127.0.0.1';
  const contexts = new Map<string, ReturnType<typeof context>>();
  const ports = new Set<number>();
  // one count for every hub and both ways in: a page of a link and the developer code
  const wrong = wrongCodes();
  // requests of the listener that only the proxy reaches, which says whom it speaks for
  const proxied = new WeakSet<IncomingMessage>();
  const address = (req: IncomingMessage) => {
    const said = proxied.has(req) ? String(req.headers['x-forwarded-for'] ?? '') : '';
    return said.split(',').at(-1)?.trim() || (req.socket.remoteAddress ?? '');
  };
  // A change that can't be written down must not end the share; it is said once.
  const said = new Set<string>();
  function tell(error: unknown) {
    const why = (error as Error).message;
    if (!said.has(why)) say.error('paperboat share:', why);
    said.add(why);
  }
  /** Writes what a request doesn't turn on: it goes on without it. */
  function keep(write: () => unknown) {
    try {
      write();
    } catch (error) {
      tell(error);
    }
  }
  /** How a request that threw ends. */
  function failed(res: ServerResponse, error: unknown) {
    if (!(error instanceof PeopleUnwritten)) return deny(res, 400);
    tell(error);
    if (res.headersSent) res.destroy();
    else sendJson(res, 500, {error: 'unwritten'});
  }
  const portsOf = (hub: Hub) => [
    ...Object.values(hub.ports),
    ...(hub.julix ? [hub.julix.port] : []),
    ...(hub.articula ? [hub.articula.port] : []),
    ...(hub.packages ?? []).map(packageStation => packageStation.port),
    ...(hub.station === undefined ? [] : [hub.station]),
  ];
  function add(hub: Hub) {
    if (!/^[a-zA-Z0-9_-]+$/.test(hub.id) || contexts.has(hub.id) || hub.token.length < 32 || !hub.name) throw Error('Invalid hub');
    const its = portsOf(hub);
    if (its.some((port, i) => !Number.isInteger(port) || port < 1 || port > 65535 || ports.has(port) || its.indexOf(port) !== i))
      throw Error('Expected distinct local ports');
    contexts.set(hub.id, context(hub));
    for (const port of its) ports.add(port);
  }
  function context(hub: Hub) {
    const base = '/h/' + hub.id,
      login = base + '/auth/sign-in',
      cookie = 'pb_' + hub.id;
    // the sessions in use, by the hash of their token; the store has them all
    const sessions = new Map<string, Session>();
    const mayOf = (may: May): May => (hub.runCode ? may : 'edit');
    // The windows of the user who shares, in the apps on this computer. They come through the share's own socket, which
    // nobody else can open (main.ts), so they have no code. A guest's id is random: none is `host`.
    const author: Session = {
      id: random(),
      hash: '',
      may: mayOf('run'),
      untold: new Map(),
      windows: new Map(),
      visiblePackages: new Map(),
      close: new Set(),
    };
    const ownName = personName(hub.author) ?? 'Host';
    const everyone = () => [author, ...sessions.values()];
    /** Who a session is now. The host's own window is the host, under their own name once a link has made them one. */
    function who(s: Session): Who | undefined {
      const p = s === author ? hub.people.host() : hub.people.session(s.hash)?.person;
      if (p) return {actor: p.id, name: p.name, color: p.color, role: p.role, may: mayOf(p.may)};
      if (s === author) return {actor: 'host', name: ownName, color: 1, role: 'host', may: author.may};
    }
    // Whose request or socket this is, as the servers behind the gateway hear it; a browser's own such headers never pass.
    function person(s: Session) {
      const them = who(s);
      if (!them) throw Error('Signed out');
      return {
        'X-Paperboat-Session-Id': s.id,
        'X-Paperboat-Person-Id': them.actor,
        'X-Paperboat-Person-Name': encodeURIComponent(them.name),
        'X-Paperboat-Person-Color': String(them.color),
        'X-Paperboat-Person-Role': them.role,
        'X-Paperboat-Person-May': them.may,
      };
    }
    // what is open to each app, to be ended when the app is stopped
    const appConnections = new Map<AppName, Set<() => void>>();
    /** `stop` ends something a session has open, to `app` when it is one. Returns what to call once it is over. */
    function holds(s: Session, app: AppName | undefined, stop: () => void) {
      let to: Set<() => void> | undefined;
      if (app) appConnections.set(app, (to = appConnections.get(app) ?? new Set()));
      s.close.add(stop);
      to?.add(stop);
      return () => {
        s.close.delete(stop);
        to?.delete(stop);
      };
    }
    const older = olderApps(hub.older ?? [], {
      shared: !!hub.runCode,
      wanted: () => !!hub.runCode && hub.people.everyGuestMayRun(),
      cut(app) {
        for (const stop of [...(appConnections.get(app) ?? [])]) stop();
      },
      back: app => bind(app),
    });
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
    const alive = 12000;
    // what the hub's own page reports itself as: the kit says "in the hub" of it, as it is no app somebody is in
    const PAGE = 'launcher';
    /** What may be said of where somebody is: no hidden file, and of Julix's only its scripts. */
    function visible(p: string) {
      if (p.startsWith('/') || p.includes('\\') || p.split('/').some(part => !part || part.startsWith('.'))) return false;
      if (/\.jl$/i.test(p)) return (hub.julix?.scripts() ?? []).includes(p);
      return true;
    }
    function here(id: string): Place[] {
      const now = Date.now();
      const places = everyone()
        .filter(s => who(s)?.actor === id)
        .flatMap(s => [...s.windows.values()])
        .filter(w => now - w.seen <= alive)
        .map(w => ({app: w.app, file: w.path && visible(w.path) ? w.path : null}));
      return [...new Map(places.map(place => [JSON.stringify(place), place])).values()];
    }
    /** How many others are in the hub now: a window of theirs said so a moment ago. */
    function present() {
      const now = Date.now();
      const there = [...sessions.values()].filter(s => [...s.windows.values()].some(w => now - w.seen <= alive)).map(who);
      return new Set(there.filter(p => p && p.role !== 'host').map(p => p!.actor)).size;
    }
    // The session identifies a person across apps. Each tab contributes its
    // current location. Never accept identity, grants or launch URLs from it.
    function workspace(s: Session, data: URLSearchParams) {
      const id = data.get('window') ?? '';
      const app = data.get('app') ?? '';
      if ((app !== PAGE && !apps.some(a => a.name === app)) || !/^[a-f0-9-]{36}$/.test(id)) return;
      const path = data.get('path') || null;
      const now = Date.now();
      const retain = alive + 120000;
      const scripts = hub.julix?.scripts() ?? [];
      for (const peer of everyone()) for (const [key, w] of peer.windows) if (now - w.seen > retain) peer.windows.delete(key);
      if (data.has('leave')) s.windows.delete(id);
      else {
        if (!s.windows.has(id) && s.windows.size >= 100) return;
        s.windows.set(id, {app, path: path && visible(path) ? path : null, seen: now});
      }
      const colors = new Map<string, number>();
      const participants = [];
      for (const peer of everyone()) {
        const them = who(peer);
        if (!them) continue;
        colors.set(them.actor, them.color);
        const live = [...peer.windows.values()].filter(w => now - w.seen <= alive);
        for (const w of live.length ? live : peer.windows.values())
          participants.push({actor: them.actor, name: them.name, documents: [w.path], online: !!live.length, lostAt: w.seen + alive});
      }
      const others = people({actor: who(s)!.actor, document: path}, participants, visible);
      // on the hub's page whoever is connected is here, whichever file they have open
      const shown = others.map(p => ({...p, state: app === PAGE && p.state === 'away' ? 'here' : p.state, color: colors.get(p.actor)}));
      return {id: hub.id, name: hub.name, apps, scripts, people: shown};
    }
    let closed = false;
    /** After a wait: answers instead when the hub was closed meanwhile, or whoever asked has gone or been taken out. */
    function lapsed(req: IncomingMessage, res: ServerResponse, s: Session) {
      // stopping a share signs nobody out
      if (closed) notNow(req, res);
      else if (s !== author && lookup(req).s !== s) sendJson(res, 401, why(s.hash));
      else return false;
      return true;
    }
    async function tellWorkspace(req: IncomingMessage, res: ServerResponse, s: Session) {
      if (req.method !== 'POST') return deny(res, 405);
      const data = await form(req);
      if (lapsed(req, res, s)) return;
      const reply = data && workspace(s, data);
      if (!reply) return deny(res, 400);
      sendJson(res, 200, reply);
    }
    const intents = new Map<string, {url: string; until: number}>();
    function why(hash: string): Refusal {
      const by = hub.people.removedBy(hash);
      return by === undefined ? {} : {gone: {by}};
    }
    /** Word of a session to an app's or a station's own server. `done` hears whether it answered, whatever it said. */
    function inform(port: number, path: string, proof: http.OutgoingHttpHeaders, body: object, done?: (answered: boolean) => void) {
      let answered = false;
      const request = http.request(
        {agent, host, port, path: '/_paperboat/' + path, method: 'POST', headers: {...proof, 'Content-Type': 'application/json'}},
        r => {
          answered = true;
          r.resume();
        },
      );
      request
        .on('error', () => {})
        .on('close', () => done?.(answered))
        .setTimeout(2000, () => request.destroy())
        .end(JSON.stringify(body));
    }
    // The share says a changed right itself, so that an app knows it also while no window of that person's asks it
    // anything. One that can't be reached, or doesn't answer in time, is told again at the next sweep. One request at a
    // time for each, so that an older right never arrives after a newer one.
    function tellRights(s: Session) {
      for (const [port, telling] of s.untold) {
        if (telling) continue;
        s.untold.set(port, true);
        const may = s.may;
        inform(port, 'rights', {'X-Paperboat-Gateway': hub.token}, {sessionId: s.id, may}, answered => {
          if (answered && may === s.may) s.untold.delete(port);
          else s.untold.set(port, false);
        });
      }
    }
    function end(s: Session) {
      sessions.delete(s.hash);
      clearPendingSession(s.id);
      for (const close of s.close) close();
      // A closed socket may only be a lost network: the apps' servers and the stations are told this session is over.
      const tell = (port: number, proof: http.OutgoingHttpHeaders) => inform(port, 'revoke', proof, {sessionId: s.id});
      for (const port of Object.values(hub.ports)) tell(port, {'X-Paperboat-Gateway': hub.token});
      if (hub.station !== undefined) tell(hub.station, {'X-Paperboat-Station-Token': hub.token});
      for (const station of packageStations()) tell(station.port, {'X-Paperboat-Station-Token': station.token});
    }
    function code() {
      try {
        const raw = hub.readCode?.()?.trim();
        if (raw && /^[a-z0-9]{5}(?:-?[a-z0-9]{5}){4}$/i.test(raw)) return codeBytes(raw);
      } catch {
        /* Whoever came with a code that can't be read is refused. */
      }
    }
    // what a developer code's session is kept with: it is over when the code changes, or what the code lets one do
    const codeMark = (bytes: Buffer) => bytes.toString('base64url') + (hub.codeRuns ? '.run' : '');
    // the mark of the code as it is now; none while it can't be read
    let current: string | undefined;
    const weekUp = (s: {made: string}) => Date.parse(s.made) + lifetime <= Date.now();
    /** Who a token's hash is signed in as. What is over isn't, whether or not that could be written down. */
    function signedIn(hash: string) {
      const found = hub.people.session(hash);
      if (!found) return;
      const {code} = found.session;
      return code !== undefined && (code !== current || weekUp(found.session)) ? undefined : found;
    }
    function sweep() {
      const now = Date.now(),
        bytes = code();
      current = bytes && codeMark(bytes);
      // Who came with the developer code goes with it, and after a week at the latest. A code that can't be read just now
      // has not changed by that: they are refused until it can be, and stay.
      keep(() => hub.people.prune(s => s.code !== undefined && (weekUp(s) || (current ? s.code !== current : !hub.readCode))));
      // who isn't signed in any more is let go; a changed right is told to the apps, and what was opened under the old one
      // is closed
      for (const s of sessions.values()) {
        const person = signedIn(s.hash)?.person;
        if (!person) {
          end(s);
          continue;
        }
        const changed = s.may !== mayOf(person.may);
        if (changed) {
          s.may = mayOf(person.may);
          for (const port of Object.values(hub.ports)) if (!s.untold.has(port)) s.untold.set(port, false);
        }
        tellRights(s);
        if (changed) for (const stop of [...s.close]) stop();
      }
      older.settle();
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
    function bind(app: AppName) {
      if (app !== 'julix' && app !== 'articula') return;
      own[app]?.bind(id => {
        sweep();
        if (!older.open(app)) return;
        for (const s of everyone()) {
          if (s.id !== id) continue;
          const them = who(s);
          return them && {session: s.id, ...them};
        }
      });
    }
    bind('julix');
    bind('articula');
    function lookup(req: IncomingMessage) {
      sweep();
      const token = tokenOf(req, hub.id);
      const hash = token ? digest(token) : '';
      let s: Session | undefined;
      const person = hash && !hub.locked?.() ? signedIn(hash)?.person : undefined;
      if (person) {
        s = sessions.get(hash) ?? {
          id: random(),
          hash,
          may: mayOf(person.may),
          untold: new Map(),
          windows: new Map(),
          visiblePackages: new Map(),
          close: new Set(),
        };
        sessions.set(hash, s);
      }
      return {token, hash, s};
    }
    // twice: for the hub, and for the page of a link, which says to whoever is in that they are
    const secure = expected.protocol === 'https:' ? '; Secure' : '';
    const cookieSet = (value: string, age: number) =>
      [base + '/', '/join'].map(path => `${cookie}=${value}; Max-Age=${age}; HttpOnly; SameSite=Lax; Path=${path}${secure}`);
    const cookies = (token: string) => cookieSet(token, IDLE / 1000);
    const signedOut = cookieSet('', 0);
    // Over in this share whether or not that can be written down; whoever asked for it is told when it can't.
    function leave(hash: string) {
      try {
        hub.people.end(hash);
      } finally {
        sweep();
      }
    }
    const by = () => hub.people.host()?.name ?? ownName;
    /** How somebody who signs out comes in again; asked while they are still in. */
    function wayBack(hash: string): Way {
      const person = hub.people.session(hash)?.person;
      if (person?.role === 'host') return 'host';
      return person && hub.people.invitations().some(i => i.many && i.used.includes(person.id)) ? 'link' : 'ask';
    }
    const link: LinkHub = {
      name: hub.name,
      base,
      people: hub.people,
      locked: () => !!hub.locked?.(),
      by,
      signedIn(req) {
        const {s} = lookup(req);
        const found = s && hub.people.session(s.hash);
        return found && {person: found.person, hash: s.hash};
      },
      cookies,
      may: mayOf,
      looked: code => keep(() => hub.people.lookedAt(code)),
      settle: sweep,
      // the one they have now is in already: that the old one could not be ended takes nothing from it
      end: hash => keep(() => leave(hash)),
      cameBack: req => keep(() => hub.people.cameBack(lookup(req).hash)),
    };
    const member: MemberHub = {
      people: hub.people,
      origin,
      here,
      may: mayOf,
      // not of a hub shared from a folder with the developer code: it serves that folder, not this computer
      make: hub.readCode ? undefined : make,
      ownWindow: () => ({name: ownName, color: 1}),
      settle: sweep,
      takeOut(id) {
        const p = hub.people.remove(id);
        if (p && p !== 'host') keep(() => hub.people.tookOut(p, by()));
        return p;
      },
    };
    async function signIn(req: IncomingMessage, res: ServerResponse, hash: string, s: Session | undefined) {
      const params = await form(req);
      if (!params) return deny(res, 400);
      const next = params.get('next') ?? '';
      const name = personName(params.get('name') ?? '');
      const bytes = code(),
        from = address(req),
        wait = wrong.wait(from),
        right = !!bytes && timingSafeEqual(bytes, codeBytes(params.get('code') ?? ''));
      let joined: ReturnType<PeopleStore['guest']> | 'unwritten' | undefined;
      if (!wait && !right) wrong.wrong(from);
      else if (!wait && name) {
        try {
          joined = hub.people.guest(name, hub.codeRuns ? 'run' : 'edit', via(req), codeMark(bytes!));
        } catch (error) {
          if (!(error instanceof PeopleUnwritten)) throw error;
          tell(error);
          joined = 'unwritten';
        }
        // only once the new one is in: who can't be written down keeps what they had
        if (typeof joined === 'object') {
          keep(() => hub.people.cameBack(hash));
          if (s) keep(() => leave(s.hash));
        }
        sweep();
      }
      if (typeof joined !== 'object')
        return sendSignInPage(res, {
          headers: {'referrer-policy': 'same-origin'},
          hubName: hub.name,
          action: login,
          encrypted,
          next: intents.has(next) ? next : undefined,
          displayName: name ?? '',
          nameMaxLength: 30,
          status: wait ? 429 : joined === 'full' ? 503 : joined === 'unwritten' ? 500 : 401,
          retryAfter: wait,
          codeError: wait
            ? 'Please wait and try again.'
            : joined === 'full'
              ? 'This hub is full.'
              : joined === 'unwritten'
                ? "This hub can't keep your sign-in right now. Tell the person who shares it."
                : name
                  ? 'Check your developer code.'
                  : undefined,
          nameError: name ? undefined : 'Enter your name.',
        });
      res.setHeader('Set-Cookie', cookies(joined.token));
      const target = intents.get(next);
      intents.delete(next);
      redirect(res, target && target.until > Date.now() ? target.url : base + '/malachite/');
    }
    async function handle(req: IncomingMessage, res: ServerResponse, url: URL) {
      const {token, hash, s} = lookup(req);
      const read = req.method === 'GET' || req.method === 'HEAD';
      // whether there is a developer code to ask for
      const coded = !!hub.readCode && !hub.locked?.();
      if (!s && read && url.pathname === base + '/auth/signed-out') return sendSignedOutPage(res, url.searchParams.get('way'));
      if (!s) {
        const out = url.pathname === login ? undefined : hub.people.removedBy(hash);
        if (out !== undefined)
          return read && req.headers.accept?.includes('text/html')
            ? sendSignInStatusPage(res, {status: 401, hubName: hub.name, message: hubGoneWords(out).join(' ')})
            : sendJson(res, 401, {gone: {by: out}});
        if (!coded) return turnAway(req, res);
      } else keep(() => hub.people.touch(hash) && res.setHeader('Set-Cookie', cookies(token)));
      if (url.pathname === base + '/auth/sign-out') {
        if (req.method !== 'POST') return deny(res, 405);
        res.setHeader('Set-Cookie', signedOut);
        const after = coded ? login : base + '/auth/signed-out?way=' + wayBack(hash);
        if (s) leave(hash);
        return redirect(res, after);
      }
      if (coded && url.pathname === login && req.method === 'POST') return signIn(req, res, hash, s);
      if (!s) {
        if (!read || (!req.headers.accept?.includes('text/html') && url.pathname !== login)) return sendJson(res, 401, why(hash));
        const next = base + '/return/' + random();
        if (intents.size >= 512) intents.delete(intents.keys().next().value!);
        if (url.pathname !== login) intents.set(next, {url: url.pathname + url.search, until: Date.now() + 600000});
        return sendSignInPage(res, {
          headers: {'referrer-policy': 'same-origin'},
          hubName: hub.name,
          action: login,
          next,
          encrypted,
          nameMaxLength: 30,
        });
      }
      const {actor, name, color, role, may} = who(s)!;
      if (url.pathname === base + '/auth/workspace') {
        return tellWorkspace(req, res, s);
      }
      if (url.pathname === base + '/auth/session' && read) {
        sendJson(res, 200, {actor, name, color, role, may});
        return;
      }
      if (url.pathname.startsWith(base + '/auth/')) {
        const asker = {
          id: actor,
          host: hub.people.session(s.hash)?.person.role === 'host',
          leave() {
            res.setHeader('Set-Cookie', signedOut);
            leave(s.hash);
          },
        };
        if (await memberRequest(member, req, res, url.pathname.slice((base + '/auth/').length), asker)) return;
      }
      if (url.pathname.startsWith(base + '/api/launcher/')) {
        const sub = url.pathname.slice((base + '/api/launcher').length);
        if (sub === '/health' && read) {
          sendJson(res, 200, {
            ok: true,
            connectivity: 'available',
            // a hub on a server, else one shared from a folder with the developer code
            hub: {id: hub.id, name: hub.name, server: !hub.readCode},
            actor,
            name,
            // New hub… on this computer is the host's to ask for
            ...(member.make && hub.people.session(s.hash)?.person.role === 'host' ? {makesHubs: true} : {}),
          });
          return;
        }
        if (sub === '/overview' && read) {
          sendJson(res, 200, await launcher.overview(role === 'host'));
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
          if (lapsed(req, res, s)) return;
          if (body === undefined) return deny(res, 400);
          const out = await launcher.consoleExec(body, role === 'host');
          if (!out.ok) {
            sendJson(res, out.status, {error: out.error});
            return;
          }
          sendJson(res, 200, {argv: out.argv, result: out.result});
          return;
        }
        return deny(res, 404);
      }
      if (url.pathname === base || url.pathname === login) return redirect(res, base + '/');
      // the hub's page and its files; the apps are at their own names below the hub's address
      const file = read && url.pathname.startsWith(base + '/') && files.get(url.pathname.slice(base.length + 1) || 'index.html');
      if (file) return sendPageFile(req, res, file);
      if (url.pathname === base + '/') return deny(res, 404);
      await forward(req, res, url, s);
    }
    async function forward(req: IncomingMessage, res: ServerResponse, url: URL, s: Session) {
      const match = /^\/(malachite|simplicial|julix|articula)(\/.*)?$/.exec(url.pathname.slice(base.length));
      if (!match) return deny(res, 404);
      const app = match[1] as App | keyof typeof own,
        mount = base + '/' + app;
      const mounted = app === 'julix' || app === 'articula' ? own[app] : undefined;
      // an app that is started again may have another port
      const portNow = () => (app === 'julix' || app === 'articula' ? mounted?.port : hub.ports[app]);
      if (!portNow()) return deny(res, 404);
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
          if (lapsed(req, res, s)) return;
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
      // An app that is being started again is waited for, so that a page asked for meanwhile is not an empty 503.
      if (!older.open(app)) {
        if (!(await older.ready(app, starting))) return closed ? notNow(req, res) : void res.writeHead(503, {'retry-after': '10'}).end();
        if (res.closed) return;
        // and whoever has gone or been taken out meanwhile gets nothing
        if (lapsed(req, res, s)) return;
      }
      const port = portNow()!;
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
      Object.assign(headers, said(app, s, stationPort, mounted));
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
      const over = holds(s, app, stop);
      res.once('close', () => {
        over();
        upstream.destroy();
      });
      // An app that ends with the computer is gone while its address still answers. A 502 there would have the kit give
      // the stream up for good.
      upstream.on('error', () => (req.headers.accept?.includes('text/event-stream') ? notNow(req, res) : deny(res, 502)));
      req.pipe(upstream);
    }
    /** What an app's server is told with a request from here: the hub, and who asks. */
    function said(app: string, s: Session, station: number | undefined, mounted?: {port: number; token: string}) {
      return {
        'X-Paperboat-Station': String(station ?? ''),
        'X-Paperboat-Gateway': mounted?.token ?? hub.token,
        'X-Paperboat-Hub-Id': hub.id,
        'X-Paperboat-Hub-Name': encodeURIComponent(hub.name),
        'X-Paperboat-Base': base + '/' + app,
        'X-Paperboat-Hub-Base': base,
        ...person(s),
        ...(mounted ? {Origin: 'http://' + host + ':' + mounted.port} : {}),
      };
    }
    function upgrade(req: IncomingMessage, socket: Duplex, head: Buffer) {
      const {hash, s} = lookup(req);
      if (!s) return refuseSocket(req, socket, why(hash));
      hub.people.touch(s.hash, false);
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
      const [, named = '', below = ''] = /^\/([a-z]+)(\/.*)$/.exec(req.url?.startsWith(base + '/') ? req.url.slice(base.length) : '') ?? [];
      const stream =
        Object.hasOwn(streams, named) && streams[named as keyof typeof streams].test(below.split('?')[0])
          ? (named as keyof typeof streams)
          : undefined;
      const mounted = stream
        ? stream === 'julix' || stream === 'articula'
          ? own[stream]
          : undefined
        : /^\/socket\?window=[a-f0-9-]{36}$/.test(script)
          ? own.julix
          : model === '/' || /^\/live\/socket\?window=[a-f0-9-]{36}$/.test(model)
            ? own.articula
            : undefined;
      const prefix = base + '/simplicial/ws/station/';
      const packaged = packageStations().find(packageStation => req.url === prefix + packageStation.port);
      const scratchpad = hub.station !== undefined && req.url === prefix + hub.station;
      const station = packaged?.port ?? (scratchpad ? hub.station : undefined);
      // an app's own server, for those that have theirs in the hub
      const served = stream === 'malachite' || stream === 'simplicial' ? hub.ports[stream] : mounted?.port;
      if (stream ? !served : !note && !mounted && (!station || (packaged && !packaged.current()))) return socket.destroy();
      const app: AppName | undefined =
        stream ?? (note ? 'malachite' : mounted ? (mounted === own.julix ? 'julix' : 'articula') : undefined);
      if (app && !older.open(app)) return socket.destroy();
      if (packaged) {
        clearPendingRoute(packaged, s.id);
        hub.stations?.touch(packaged);
      }
      const request = http.request({
        agent,
        host,
        port: stream ? served : note ? hub.ports.malachite : (mounted?.port ?? station),
        path: stream ? below : note ? edit : mounted ? script || model : '/',
        headers: {
          ...pick(req.headers, ['sec-websocket-key', 'sec-websocket-version', 'sec-websocket-protocol']),
          Connection: 'Upgrade',
          Upgrade: 'websocket',
          // a stream's socket carries what its request did; the other sockets, who asks
          ...(stream
            ? said(stream, s, hub.station, mounted)
            : {
                ...(mounted ? {Origin: 'http://' + host + ':' + mounted.port} : {}),
                ...person(s),
                ...(note || mounted
                  ? {'X-Paperboat-Gateway': mounted?.token ?? hub.token, 'X-Paperboat-Hub-Id': hub.id}
                  : {'X-Paperboat-Station-Token': packaged?.token ?? hub.token, Origin: 'http://127.0.0.1:' + station}),
              }),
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
      const over = holds(s, app, stop);
      if (packaged) {
        const close = packageConnections.get(packaged) ?? new Set<() => void>();
        close.add(stop);
        packageConnections.set(packaged, close);
      }
      socket.on('error', stop).once('close', () => {
        over();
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
    // the host's own window, which has the host's requests too
    async function hostRequest(req: IncomingMessage, res: ServerResponse, route: string) {
      sweep();
      if (!(await memberRequest(member, req, res, route, {id: who(author)!.actor, host: true}))) deny(res, 404);
    }
    const door = {
      request(req: IncomingMessage, res: ServerResponse) {
        // some answers carry codes
        res.setHeader('Cache-Control', 'no-store');
        const answered =
          req.url === '/auth/workspace'
            ? tellWorkspace(req, res, author)
            : req.url?.startsWith('/auth/')
              ? hostRequest(req, res, req.url.slice('/auth/'.length))
              : passes(req)
                ? forward(req, res, new URL(base + req.url, origin), author)
                : deny(res, 404);
        answered?.catch(error => failed(res, error));
      },
      upgrade(req: IncomingMessage, socket: Duplex, head: Buffer) {
        if (!passes(req)) return socket.destroy();
        req.url = base + req.url;
        forwardSocket(req, socket, head, author);
      },
    };
    /** The hub is no longer shared: everybody is let go, and stays in People. */
    function close() {
      closed = true;
      older.stop();
      for (const s of sessions.values()) end(s);
      for (const stop of author.close) stop();
    }
    return {handle, sweep, upgrade, door, link, close, present, stop: older.stop, ports: portsOf(hub)};
  }
  for (const hub of hubs) add(hub);
  const links = linkRequests(() => [...contexts.values()].map(c => c.link), wrong, address, away);
  function route(req: IncomingMessage) {
    if (req.headers.host !== expected.host || !req.url?.startsWith('/') || req.url.includes('\\')) return;
    if (
      (req.headers.origin !== undefined || (req.method !== 'GET' && req.method !== 'HEAD') || req.headers.upgrade) &&
      req.headers.origin !== origin
    )
      return;
    const url = new URL(req.url, origin);
    if (url.pathname !== req.url.split('?')[0]) return;
    return url;
  }
  const idAt = (url: URL | undefined) => (url?.pathname.startsWith('/h/') ? url.pathname.split('/')[2] : undefined);
  const hubAt = (url: URL | undefined) => contexts.get(idAt(url) ?? '');
  // After the service started again, a page of a hub is open and asks before the hub is served. It waits: a refusal would
  // tell it that it has been put out, and it would take what was typed there with it
  async function arrival(id: string, gone: () => boolean) {
    for (const late = Date.now() + COMING; !contexts.has(id) && unserved(id) === 'starting' && !gone() && Date.now() < late; )
      await delay(100);
    return contexts.get(id);
  }
  /** Whether the request is signed in to the hub `id`, which is not among these. */
  const signedInAt = (req: IncomingMessage, id: string) => {
    const token = tokenOf(req, id);
    return !!token && kept(id, digest(token));
  };
  function request(req: IncomingMessage, res: ServerResponse) {
    res.setHeader('Cache-Control', 'no-store');
    res.setHeader('Referrer-Policy', 'same-origin');
    res.setHeader('X-Content-Type-Options', 'nosniff');
    try {
      const url = route(req);
      if (url && LINKS.has(url.pathname)) return void links(req, res, url.pathname).catch(error => failed(res, error));
      const handle = (hub: NonNullable<ReturnType<typeof hubAt>>) =>
        hub.handle(req, res, url!).catch(e => (e instanceof ListUnread ? sendJson(res, 502, {error: e.message}) : failed(res, e)));
      const hub = hubAt(url);
      if (hub) return void handle(hub);
      const id = idAt(url);
      if (id === undefined) return deny(res);
      // an address that is none answers as a hub does to somebody who isn't signed in
      if (!unserved(id)) return signedInAt(req, id) ? notNow(req, res) : turnAway(req, res);
      // it is still to be served, as after a restart: a refusal would tell an open page that its sign-in is gone
      void arrival(id, () => res.destroyed)
        .then(hub => {
          if (hub) return handle(hub);
          // not now, which is not the same as no
          if (!res.destroyed) notNow(req, res);
        })
        .catch(error => failed(res, error));
    } catch {
      deny(res, 400);
    }
  }
  function upgraded(req: IncomingMessage, socket: Duplex, head: Buffer) {
    try {
      const url = route(req),
        hub = hubAt(url),
        id = idAt(url);
      if (hub) return hub.upgrade(req, socket, head);
      if (!id) return socket.destroy();
      // a socket that fails unanswered is tried again
      if (!unserved(id)) return signedInAt(req, id) ? void socket.destroy() : refuseSocket(req, socket, {});
      socket.on('error', () => socket.destroy());
      void arrival(id, () => socket.destroyed)
        .then(hub => (hub ? hub.upgrade(req, socket, head) : socket.destroy()))
        .catch(() => socket.destroy());
    } catch {
      socket.destroy();
    }
  }
  const server = http.createServer(request).on('upgrade', upgraded);
  const timer = setInterval(() => {
    for (const h of contexts.values()) h.sweep();
  }, 1000).unref();
  server.once('close', () => {
    clearInterval(timer);
    for (const h of contexts.values()) h.stop();
  });
  return Object.assign(server, {
    /** What `openDoor` (paperboat-collab's share.ts) hands on for a hub. */
    door: (id: string) => contexts.get(id)!.door,
    /** How many others are in that hub now. */
    present: (id: string) => contexts.get(id)?.present() ?? 0,
    add,
    remove(id: string) {
      const hub = contexts.get(id);
      if (!hub) return;
      contexts.delete(id);
      for (const port of hub.ports) ports.delete(port);
      hub.close();
    },
    /** A second listener with the same requests, on which `X-Forwarded-For` counts: for the address's proxy alone. */
    proxied: () =>
      http
        .createServer((req, res) => {
          proxied.add(req);
          request(req, res);
        })
        .on('upgrade', (req, socket, head) => {
          proxied.add(req);
          upgraded(req, socket, head);
        }),
  });
}
