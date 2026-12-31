// Two made-up hubs behind a gateway, one shared with a developer code and with links, one with links alone, and how the
// tests of who belongs to a hub ask them.
import '../../../scripts/own-folders.mts';
import type {TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {once} from 'node:events';
import {mkdirSync, mkdtempSync, realpathSync, renameSync, rmSync} from 'node:fs';
import http, {type IncomingHttpHeaders} from 'node:http';
import type {AddressInfo} from 'node:net';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {gateway, type Hub} from '../src/gateway.ts';
import type {Make} from '../src/join.ts';
import {PeopleStore, type Invitation} from '../src/people.ts';

const host = '127.0.0.1';
export const code = 'j'.repeat(25);

export type Answer = {status: number; headers: IncomingHttpHeaders; text: string; body: any; cookies: string[]};
export type Ask = {
  method?: string;
  headers?: http.OutgoingHttpHeaders;
  cookie?: string;
  json?: unknown;
  body?: string;
  port?: number;
  socketPath?: string;
};

export async function listen(t: TestContext, server: http.Server) {
  server.listen(0, host);
  await once(server, 'listening');
  t.after(() => {
    server.closeAllConnections();
    server.close();
  });
  return (server.address() as AddressInfo).port;
}

/** `a`: shared with a developer code and with links; `b`: with links alone. */
export async function shared(
  t: TestContext,
  more: {
    home?: string;
    runCode?: boolean;
    code?: () => string;
    origin?: string;
    starting?: number;
    a?: (hub: Hub) => Partial<Hub>;
    b?: Partial<Hub>;
    /** The folder of the hub's page, as built. */
    page?: string;
    /** How the service makes a hub for a host. */
    make?: Make;
  } = {},
) {
  const home = more.home ?? realpathSync(mkdtempSync(join(tmpdir(), 'join-')));
  if (!more.home) t.after(() => rmSync(home, {recursive: true, force: true}));
  const revoked: {hub: string; session: string}[] = [];
  let clock = Date.now();
  const hub = async (id: string, name: string): Promise<Hub> => {
    const app = () =>
      http.createServer(async (req, res) => {
        if (req.url === '/_paperboat/revoke') {
          let text = '';
          for await (const part of req) text += part;
          revoked.push({hub: id, session: JSON.parse(text).sessionId});
          return void res.end();
        }
        if (req.url === '/events') return void res.writeHead(200).write('hello');
        res.end(JSON.stringify(req.headers));
      });
    return {
      id,
      name,
      author: 'Mara Lind',
      token: id.repeat(32),
      ports: {malachite: await listen(t, app()), simplicial: await listen(t, app())},
      people: PeopleStore.open(home, id, () => clock),
    };
  };
  const plain: Hub = {
    ...(await hub('a', 'Furuta Lab')),
    readCode: more.code ?? (() => code),
    runCode: more.runCode,
    codeRuns: more.runCode,
  };
  const a: Hub = {...plain, ...more.a?.(plain)};
  const b: Hub = {...(await hub('b', 'Rig <Bench>')), ...more.b};
  // the gateway is told its address before it listens: this holds the port, and the gateway takes it over
  const held = http.createServer().listen(0, host);
  await once(held, 'listening');
  const {port} = held.address() as AddressInfo;
  const origin = more.origin ?? `http://${host}:${port}`;
  // how long a request waits for an app that is being started
  const server = gateway([a, b], origin, {starting: more.starting, page: more.page, make: more.make});
  server.listen(held);
  await once(server, 'listening');
  t.after(() => {
    server.closeAllConnections();
    server.close();
  });

  const ask = (path: string, how: Ask = {}) =>
    new Promise<Answer>((resolve, reject) => {
      const method = how.method ?? (how.json !== undefined || how.body !== undefined ? 'POST' : 'GET');
      const text = how.json === undefined ? how.body : JSON.stringify(how.json);
      const headers: http.OutgoingHttpHeaders = {
        host: new URL(origin).host,
        ...(method === 'GET' || method === 'HEAD' ? {} : {origin}),
        ...(how.json === undefined ? {} : {'content-type': 'application/json'}),
        ...(how.cookie ? {cookie: how.cookie} : {}),
        ...(text === undefined ? {} : {'content-length': Buffer.byteLength(text)}),
        ...how.headers,
      };
      for (const name in headers) if (headers[name] === undefined) delete headers[name];
      const where = how.socketPath ? {socketPath: how.socketPath} : {host, port: how.port ?? port};
      http
        .request({...where, path, method, headers, agent: false}, res => {
          let all = '';
          res.on('data', part => (all += part));
          res.on('end', () => {
            let body: unknown;
            try {
              body = JSON.parse(all);
            } catch {}
            const cookies = res.headers['set-cookie'] ?? [];
            resolve({status: res.statusCode!, headers: res.headers, text: all, body, cookies});
          });
          res.on('error', reject);
        })
        .on('error', reject)
        .end(text);
    });
  const cookieOf = (answer: Answer) => answer.cookies[0].split(';')[0];
  /** Comes in with a link's code, as the page does. */
  const comeIn = async (linkCode: string, name: string) => {
    const answer = await ask('/join', {json: {code: linkCode, name}});
    assert.equal(answer.status, 200, answer.text);
    return cookieOf(answer);
  };
  const hostOf = (at: Hub, name = 'Mika') => comeIn(at.people.hostLink().code, name);
  const invite = async (cookie: string, of: Partial<{many: boolean; may: string; days: number | null}> = {}, id = 'a') => {
    const answer = await ask(`/h/${id}/auth/invitations`, {cookie, json: {many: false, may: 'edit', days: 7, ...of}});
    assert.equal(answer.status, 200, answer.text);
    return {...(answer.body as Omit<Invitation, 'used'> & {link: string; used: number}), code: answer.body.link.split('#')[1]};
  };
  const people = async (cookie: string, id = 'a') => (await ask(`/h/${id}/auth/people`, {cookie})).body;
  const signIn = async (name: string) => {
    const body = String(new URLSearchParams({name, code}));
    const answer = await ask('/h/a/auth/sign-in', {body, headers: {'content-type': 'application/x-www-form-urlencoded'}});
    assert.equal(answer.status, 303, answer.text);
    return cookieOf(answer);
  };
  /** An event stream, held open; `ended` is true once it is cut. */
  const stream = async (cookie: string, id = 'a') => {
    const state = {ended: false};
    await new Promise<void>((resolve, reject) => {
      const req = http.get({host, port, path: `/h/${id}/malachite/events`, headers: {cookie, host: new URL(origin).host}}, res => {
        assert.equal(res.statusCode, 200);
        res.once('data', () => resolve());
        res.on('error', () => {}).once('close', () => (state.ended = true));
      });
      req.on('error', reject);
      t.after(() => void req.destroy());
    });
    return state;
  };
  const later = (ms: number) => (clock += ms);
  /** From now on no change of a hub's people can be written; what is returned puts the file back. */
  const unwritable = (id = 'a') => {
    const file = join(home, 'shared', id, 'people.json');
    renameSync(file, file + '.aside');
    mkdirSync(join(file, 'in the way'), {recursive: true});
    return () => {
      rmSync(file, {recursive: true});
      renameSync(file + '.aside', file);
    };
  };
  return {unwritable, home, origin, port, server, a, b, ask, comeIn, hostOf, invite, people, signIn, stream, cookieOf, later, revoked};
}
/** How a socket that is refused ends, heard by a browser's own kind of client: the close code and the reason. */
export const socketEnd = (url: string, headers: Record<string, string>, protocols?: string[]) =>
  new Promise<[number, string]>(resolve => {
    // Node's WebSocket takes the headers that a browser sends by itself
    const socket = new WebSocket(url.replace(/^http/, 'ws'), {headers, protocols} as unknown as string[]);
    socket.onclose = ({code, reason}) => resolve([code, reason]);
    // one that was not let in may end in an error alone: the test fails on it, and doesn't wait for good
    socket.onerror = () => resolve([1006, '']);
  });
export const until = async (done: () => boolean) => {
  for (let i = 0; i < 200 && !done(); i++) await delay(10);
  assert.ok(done());
};
