// The requests about who belongs to a hub: the page of a link and its two questions (`/join`), and what the People tab
// asks (`…/auth/people`, `…/auth/invitations`, `…/auth/leave`). Who is asking is the gateway's to say; what is kept is
// the store's (people.ts).
import {randomBytes} from 'node:crypto';
import type {IncomingMessage, ServerResponse} from 'node:http';
import {isIPv6} from 'node:net';
import {sendJoinPage} from '@paperboatlab/ui/join-server';
import {NotMade} from './make.ts';
import {linkCode, personName, type Invitation, type May, type Person, type PeopleStore} from './people.ts';
import {say} from './say.ts';

export function sendJson(res: ServerResponse, status: number, payload: unknown) {
  res.writeHead(status, {'content-type': 'application/json'}).end(JSON.stringify(payload));
}
const done = (res: ServerResponse) => void res.writeHead(204).end();
/** Before a body is read: the rest of it isn't wanted, so the connection ends with the answer. */
const refuse = (res: ServerResponse, status: number) => void res.writeHead(status, {connection: 'close'}).end();

const MOST_BODY = 16 * 1024;
type Fields = Record<string, (value: unknown) => boolean>;

/**
 * The object a request that changes something carries: JSON of at most 16 KB with these fields and no other. One that is
 * too large, or says it is something else, is refused with nothing of it read. Undefined: it was answered here.
 */
async function change(req: IncomingMessage, res: ServerResponse, fields: Fields) {
  if (req.headers['content-type']?.split(';')[0].trim().toLowerCase() !== 'application/json') return refuse(res, 415);
  if (req.headers['transfer-encoding'] !== undefined) return refuse(res, 411); // no telling how much would come
  if (Number(req.headers['content-length'] ?? 0) > MOST_BODY) return refuse(res, 413);
  const parts: Buffer[] = [];
  for await (const part of req) parts.push(part as Buffer);
  const text = Buffer.concat(parts).toString('utf8');
  let body: unknown;
  try {
    body = text ? JSON.parse(text) : {};
  } catch {
    return void res.writeHead(400).end();
  }
  const ok =
    !!body &&
    typeof body === 'object' &&
    !Array.isArray(body) &&
    Object.entries(body).every(([key, value]) => Object.hasOwn(fields, key) && fields[key](value));
  if (!ok) return void res.writeHead(400).end();
  return body as Record<string, unknown>;
}

const oneOf =
  (...all: unknown[]) =>
  (v: unknown) =>
    all.includes(v);
const string = (v: unknown) => typeof v === 'string';
const NEW_HUB: Fields = {name: string};
const INVITATION: Fields = {many: oneOf(true, false), may: oneOf('edit', 'run'), days: oneOf(1, 7, 30, null)};

/**
 * What wrong codes are counted by: an IPv4 address, or the /64 of an IPv6 one, which one machine may have all of. An IPv4
 * address written as an IPv6 one is itself, and so is an address of a Tailscale network (fd7a:115c:a1e0::/48): each is a
 * computer's own, many of them in one /64.
 */
function network(address: string) {
  const bare = address.split('%')[0];
  if (!isIPv6(bare)) return address;
  // a URL writes every IPv6 address the same way, all in hexadecimal
  const [head, tail] = new URL(`http://[${bare}]`).hostname.slice(1, -1).split('::');
  const left = head ? head.split(':') : [];
  const right = tail ? tail.split(':') : [];
  const groups = [...left, ...Array<string>(8 - left.length - right.length).fill('0'), ...right];
  if (groups.slice(0, 3).join(':') === 'fd7a:115c:a1e0') return groups.join(':');
  if (groups.slice(0, 6).join(':') !== '0:0:0:0:0:ffff') return groups.slice(0, 4).join(':') + '::/64';
  return groups
    .slice(6)
    .flatMap(group => [parseInt(group, 16) >> 8, parseInt(group, 16) & 255])
    .join('.');
}

/**
 * Wrong codes, by the address they came from: after the tenth within a minute that address waits, 1 s and twice as long
 * after each further one, up to 30 s. Nobody else's right code waits for it.
 */
export function wrongCodes(now: () => number = Date.now) {
  const addresses = new Map<string, {wrong: number[]; until: number}>();
  return {
    /** The seconds `address` has to wait before a code of its is looked at. */
    wait: (address: string) => Math.max(0, Math.ceil(((addresses.get(network(address))?.until ?? 0) - now()) / 1000)),
    wrong(address: string) {
      const at = now();
      address = network(address);
      const from = addresses.get(address) ?? {wrong: [], until: 0};
      from.wrong = [...from.wrong.filter(t => at - t < 60_000), at].slice(-20);
      if (from.wrong.length >= 10) from.until = at + Math.min(30, 2 ** (from.wrong.length - 10)) * 1000;
      addresses.delete(address);
      addresses.set(address, from);
      if (addresses.size > 10_000) addresses.delete(addresses.keys().next().value!);
    },
  };
}
export type WrongCodes = ReturnType<typeof wrongCodes>;

/** An app's page says where it opened from; the Launcher's is Electron. */
export const via = (req: IncomingMessage) => (/\bElectron\//.test(req.headers['user-agent'] ?? '') ? 'app' : 'browser');

/** A hub, as the page of a link needs it. */
export type LinkHub = {
  name: string;
  /** `/h/<id>`. */
  base: string;
  people: PeopleStore;
  locked: () => boolean;
  /** The host, by name. */
  by: () => string;
  /** Who this browser is in this hub, when it is in it. */
  signedIn: (req: IncomingMessage) => {person: Person; hash: string} | undefined;
  /** The session's cookie, for the hub and for this page. */
  cookies: (token: string) => string[];
  /** The right a person has on this share, of the one People gives them. */
  may: (may: May) => May;
  /** A link that still lets somebody in was seen by somebody who is not in the hub. */
  looked: (code: string) => void;
  /** Told once somebody has come in. */
  settle: () => void;
  /** Ends a session, and what it has open. */
  end: (hash: string) => void;
  /** This browser has just come in: a removal it may be told of is over. */
  cameBack: (req: IncomingMessage) => void;
};

/** A ticket is good once, and this long. */
const TICKET_MS = 60_000;
/** The most tickets at a time: who has a good link may ask for as many as they like. */
const TICKETS = 1000;

/**
 * What an app is handed in place of a code, in `paperboat://join/…#<ticket>`: a link that the system gives a program as
 * an argument is every user's to read. Kept in memory only, with the name typed on the page.
 */
function ticketStore() {
  const kept = new Map<string, {code: string; name?: string; until: number}>();
  return {
    give(code: string, typed: unknown) {
      // they are in the order they end
      for (const [old, {until}] of kept) {
        if (until > Date.now() && kept.size < TICKETS) break;
        kept.delete(old);
      }
      const ticket = randomBytes(16).toString('base64url');
      kept.set(ticket, {code, name: personName(typed), until: Date.now() + TICKET_MS});
      return ticket;
    },
    take(ticket: unknown) {
      const found = kept.get(ticket as string);
      kept.delete(ticket as string);
      if (found && found.until > Date.now()) return {code: found.code, name: found.name};
    },
  };
}

/** The requests about a link. */
export const LINKS = new Set(['/join', '/join/look', '/join/ticket', '/join/code']);

/**
 * `GET /join`, `POST /join/look`, `POST /join`, and the app's `POST /join/ticket` and `POST /join/code`: anybody's, and
 * the same whatever hubs there are. `away`: whether the code is good for a hub that is shared and not served just now.
 */
export function linkRequests(
  hubs: () => Iterable<LinkHub>,
  wrong: WrongCodes,
  address: (req: IncomingMessage) => string,
  away: (code: string) => boolean,
) {
  /** The hub the code is good for; `away`: one that can't be reached just now. */
  function find(code: string | undefined) {
    if (!code) return;
    for (const hub of hubs()) {
      const link = hub.people.link(code);
      if (link) return hub.locked() ? 'away' : {hub, link, code};
    }
    if (away(code)) return 'away';
  }
  const tickets = ticketStore();
  return async (req: IncomingMessage, res: ServerResponse, path: string) => {
    if (path === '/join' && (req.method === 'GET' || req.method === 'HEAD')) return sendJoinPage(res);
    if (req.method !== 'POST') return void res.writeHead(405).end();
    const fields: Fields = path === '/join/code' ? {ticket: string} : path === '/join/look' ? {code: string} : {code: string, name: string};
    const body = await change(req, res, fields);
    if (!body) return;
    const from = address(req);
    const wait = wrong.wait(from);
    if (wait) return void res.writeHead(429, {'retry-after': String(wait)}).end();
    if (path === '/join/code') {
      const taken = tickets.take(body.ticket);
      if (taken) return sendJson(res, 200, taken);
      wrong.wrong(from);
      return sendJson(res, 410, {state: 'off'});
    }
    const found = find(linkCode(body.code));
    // the link is good: it is not counted as a wrong code, and can be tried again
    if (found === 'away') return void res.writeHead(503, {'retry-after': '10'}).end();
    if (!found) {
      wrong.wrong(from);
      return sendJson(res, path === '/join' ? 409 : 200, {state: 'off'});
    }
    const {hub, link, code} = found;
    const mine = hub.signedIn(req);
    // whoever is in goes to the hub and leaves the link as it is; a host's link makes a guest's browser the host's
    const here = !!mine && (link.kind === 'guest' || mine.person.role === 'host');
    const url = hub.base + '/';
    const of = {for: link.kind, hub: {name: hub.name}, by: hub.by()};
    const may = hub.may(link.may);
    if (path !== '/join') {
      if (!here && link.state === 'used') return sendJson(res, 200, {state: 'used', ...of});
      if (path === '/join/ticket') return sendJson(res, 200, {ticket: tickets.give(code, body.name)});
      if (here) return sendJson(res, 200, {state: 'open', ...of, may, here, url});
      if (link.kind === 'guest') hub.looked(code);
      return sendJson(res, 200, {state: 'open', ...of, may, here});
    }
    if (here) return sendJson(res, 200, {url});
    const joined = hub.people.take(code, body.name, via(req));
    if (joined === 'name') return sendJson(res, 400, {error: 'name'});
    if (joined === 'used') return sendJson(res, 409, {state: 'used', ...of});
    if (typeof joined === 'string') return sendJson(res, 409, {state: joined});
    if (mine) hub.end(mine.hash);
    hub.cameBack(req);
    hub.settle();
    res.setHeader('Set-Cookie', hub.cookies(joined.token));
    sendJson(res, 200, {url});
  };
}

/** Where somebody is: an app, and the file open there, when it is one the asker may read. */
export type Place = {app: string; file: string | null};

/** What the gateway says of a hub to whoever is in it. */
export type MemberHub = {
  people: PeopleStore;
  /** The address the hub is reached at, for the links. */
  origin: string;
  /** Where a person is, by their id; `host`: the host's own window while nobody is the host by a link. */
  here: (id: string) => Place[];
  /** The right a person has on this share, of the one People gives them. */
  may: (may: May) => May;
  /** The host's own window as a person, while nobody is the host by a link. */
  ownWindow: () => {name: string; color: number};
  /** Signs out what the store no longer has, and ends what it has open. */
  settle: () => void;
  /** Takes somebody out. */
  takeOut: (id: string) => Person | 'host' | undefined;
  /** Makes a hub beside this one, where this computer's service can: `maker` is its host by name (make.ts). */
  make?: Make;
};
/** A new hub as its maker is told of it; `code` makes them its host there, once and within a minute. */
export type Make = (name: string, maker: string) => Promise<{id: string; name: string; url: string; code: string}>;
/** Who asks: a person, or `host` for the host's own window while nobody is the host by a link. */
export type Asker = {id: string; host: boolean; leave?: () => void};

/** A person as the People tab gets them; the host also hears with which invitation they came. */
function row(hub: MemberHub, p: Person, forHost: boolean) {
  const last = [...p.sessions].sort((a, b) => a.seen.localeCompare(b.seen)).at(-1);
  const {id, name, color, role} = p;
  const came = forHost ? hub.people.cameWith(id)?.id : undefined;
  return {id, name, color, role, may: hub.may(p.may), here: hub.here(id), seen: hub.people.seen(p), via: last?.via ?? 'app', came};
}
const invitation = (hub: MemberHub, {id, code, many, may, until, used, looked}: Invitation) => ({
  id,
  link: hub.origin + '/join#' + code,
  many,
  may: hub.may(may),
  until,
  used: used.length,
  looked: !!looked,
});

/** The requests of somebody who is in, by the path under `/auth/`. False: `route` is none of them. */
export async function memberRequest(hub: MemberHub, req: IncomingMessage, res: ServerResponse, route: string, asker: Asker) {
  const [, what, id, ...more] = /^(people|invitations|leave|hubs)(?:\/([\w-]{1,64}))?(\/.*)?$/.exec(route) ?? [];
  if (!what || more[0] !== undefined) return false;
  const only = (...methods: string[]) => (methods.includes(req.method!) ? true : (res.writeHead(405).end(), false));
  const hosts = () => (asker.host ? true : (refuse(res, 403), false));
  if (what === 'leave') {
    if (id || !asker.leave) return false;
    if (only('POST') && (await change(req, res, {}))) {
      asker.leave();
      done(res);
    }
  } else if (what === 'hubs') {
    if (id || !hub.make) return false;
    if (!hosts() || !only('POST')) return true;
    const body = await change(req, res, NEW_HUB);
    if (!body) return true;
    try {
      sendJson(res, 200, await hub.make(String(body.name ?? ''), hub.people.person(asker.id)!.name));
    } catch (error) {
      if (error instanceof NotMade) sendJson(res, error.status, {error: error.message});
      else {
        // what failed may name folders of this computer: that is for its log
        say.error('paperboat share: a hub could not be made: ' + (error as Error).message);
        sendJson(res, 500, {error: 'The server couldn’t make the hub. Its log says why.'});
      }
    }
  } else if (what === 'people' && !id) {
    if (!only('GET', 'HEAD')) return true;
    const everybody = hub.people.people().map(p => row(hub, p, asker.host));
    const own = !hub.people.host() && (asker.id === 'host' || hub.here('host').length > 0);
    const window = () => ({
      id: 'host',
      ...hub.ownWindow(),
      role: 'host',
      may: hub.may('run'),
      here: hub.here('host'),
      seen: new Date().toISOString(),
      via: 'app',
    });
    sendJson(res, 200, {
      me: asker.id,
      people: own ? [window(), ...everybody] : everybody,
      ...(asker.host ? {invitations: hub.people.invitations().map(i => invitation(hub, i))} : {}),
    });
  } else if (what === 'people') {
    if (!hosts() || !only('PATCH', 'DELETE')) return true;
    const body = await change(req, res, req.method === 'PATCH' ? {may: oneOf('edit', 'run')} : {});
    if (!body) return true;
    if (req.method === 'PATCH' && !body.may) return (res.writeHead(400).end(), true);
    const person = req.method === 'PATCH' ? hub.people.setMay(id, body.may as May) : hub.takeOut(id);
    if (!person) res.writeHead(404).end();
    else if (person === 'host') res.writeHead(403).end();
    else {
      hub.settle();
      // a link for several people that they came with lets them straight back in: it is named, to be taken back
      const still = req.method === 'DELETE' && hub.people.invitations().find(i => i.many && i.used.includes(id));
      if (req.method === 'PATCH') sendJson(res, 200, row(hub, person, true));
      else if (still) sendJson(res, 200, {invitation: invitation(hub, still)});
      else done(res);
    }
  } else {
    if (!hosts() || !only(id ? 'PATCH' : 'POST', ...(id ? ['DELETE'] : []))) return true;
    const body = await change(req, res, req.method === 'DELETE' ? {} : INVITATION);
    if (!body) return true;
    if (req.method === 'DELETE') {
      if (hub.people.takeBack(id)) done(res);
      else res.writeHead(404).end();
      return true;
    }
    const of = body as {many?: boolean; may?: May; days?: 1 | 7 | 30 | null};
    if (!id && (of.many === undefined || !of.may || of.days === undefined)) return (res.writeHead(400).end(), true);
    const made = id ? hub.people.changeInvitation(id, of) : hub.people.invite(of as Required<typeof of>);
    if (!made) res.writeHead(404).end();
    else if (made === 'full') sendJson(res, 409, {error: 'full'});
    else sendJson(res, 200, invitation(hub, made));
  }
  return true;
}
