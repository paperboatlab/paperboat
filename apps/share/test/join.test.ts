// A hub shared with links, through the gateway: the page of a link, who may ask what about the people, and what nobody
// learns or gets. The hubs are made up.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {once} from 'node:events';
import {mkdtempSync, readdirSync, readFileSync, realpathSync, rmSync, statSync} from 'node:fs';
import http, {type IncomingHttpHeaders} from 'node:http';
import type {AddressInfo} from 'node:net';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {openDoor} from '@paperboatlab/collab/share';
import {gateway, type Hub} from '../src/gateway.ts';
import {digest, PeopleStore, type Invitation} from '../src/people.ts';

const host = '127.0.0.1';
const code = 'j'.repeat(25);

type Answer = {status: number; headers: IncomingHttpHeaders; text: string; body: any; cookies: string[]};
type Ask = {
  method?: string;
  headers?: http.OutgoingHttpHeaders;
  cookie?: string;
  json?: unknown;
  body?: string;
  port?: number;
  socketPath?: string;
};

async function listen(t: TestContext, server: http.Server) {
  server.listen(0, host);
  await once(server, 'listening');
  t.after(() => {
    server.closeAllConnections();
    server.close();
  });
  return (server.address() as AddressInfo).port;
}

/** `a`: shared with a developer code and with links; `b`: with links alone. */
async function shared(t: TestContext, more: {home?: string; runCode?: boolean; code?: () => string; origin?: string} = {}) {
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
  const a: Hub = {...(await hub('a', 'Furuta Lab')), readCode: more.code ?? (() => code), runCode: more.runCode};
  const b = await hub('b', 'Rig <Bench>');
  // the gateway is told its address before it listens: this holds the port, and the gateway takes it over
  const held = http.createServer().listen(0, host);
  await once(held, 'listening');
  const {port} = held.address() as AddressInfo;
  const origin = more.origin ?? `http://${host}:${port}`;
  const server = gateway([a, b], origin);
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
  return {home, origin, port, server, a, b, ask, comeIn, hostOf, invite, people, signIn, stream, cookieOf, later, revoked};
}
const until = async (done: () => boolean) => {
  for (let i = 0; i < 200 && !done(); i++) await delay(10);
  assert.ok(done());
};

test('the page of a link is one page for every code, and says nothing of any hub', async t => {
  const {ask} = await shared(t);
  const page = await ask('/join');
  assert.equal(page.status, 200);
  assert.equal(page.headers['cache-control'], 'no-store');
  assert.match(String(page.headers['content-security-policy']), /default-src 'none'.*script-src 'sha256-/);
  assert.doesNotMatch(page.text, /Furuta|Rig|Mara/);
  assert.match(page.text, /history\.replaceState\(null, '', '\/join'\)/);
  assert.equal((await ask('/join?code=anything')).text, page.text);
  assert.equal((await ask('/join', {method: 'HEAD'})).status, 200);
  assert.equal((await ask('/join', {headers: {origin: 'https://other.invalid'}})).status, 403);
  assert.equal((await ask('/join', {headers: {host: 'other.invalid'}})).status, 403);
  assert.equal((await ask('/join/look')).status, 405);
});

test('a host link makes the host and an invitation a guest, each with a cookie for the hub and for the page', async t => {
  const {a, ask, comeIn, invite, people, origin} = await shared(t);
  const first = a.people.hostLink().code;
  assert.deepEqual((await ask('/join/look', {json: {code: first}})).body, {
    state: 'open',
    for: 'host',
    hub: {name: 'Furuta Lab'},
    by: 'Mara Lind',
    may: 'run',
    here: false,
  });
  const joined = await ask('/join', {json: {code: first.toLowerCase().replaceAll('-', ''), name: 'Mika'}});
  assert.deepEqual([joined.status, joined.body], [200, {url: '/h/a/'}]);
  assert.equal(joined.headers['cache-control'], 'no-store');
  const token = joined.cookies[0].split(';')[0].slice('pb_a='.length);
  assert.deepEqual(
    joined.cookies,
    ['/h/a/', '/join'].map(path => `pb_a=${token}; Max-Age=34560000; HttpOnly; SameSite=Lax; Path=${path}`),
  );
  const mika = 'pb_a=' + token;
  assert.deepEqual((await ask('/h/a/auth/session', {cookie: mika})).body, {actor: a.people.host()!.id, name: 'Mika', color: 1});

  const invitation = await invite(mika, {may: 'run'});
  assert.equal(invitation.link, `${origin}/join#${invitation.code}`);
  assert.deepEqual([invitation.many, invitation.may, invitation.used, invitation.looked], [false, 'run', 0, false]);
  assert.deepEqual((await ask('/join/look', {json: {code: invitation.code}})).body, {
    state: 'open',
    for: 'guest',
    hub: {name: 'Furuta Lab'},
    by: 'Mika',
    may: 'run',
    here: false,
  });
  assert.equal((await people(mika)).invitations[0].looked, true);
  const ada = await comeIn(invitation.code, 'Ada');
  const seen = await people(ada);
  assert.equal(seen.invitations, undefined);
  assert.deepEqual(
    seen.people.map((p: any) => [p.name, p.role, p.may, p.color, p.via]),
    [
      ['Mika', 'host', 'run', 1, 'browser'],
      ['Ada', 'guest', 'run', 2, 'browser'],
    ],
  );
  assert.equal(seen.me, seen.people[1].id);
  assert.deepEqual((await people(mika)).invitations, []); // used up
  const app = await ask('/h/a/malachite/', {cookie: ada});
  assert.equal(app.body['x-paperboat-person-name'], 'Ada');
  assert.equal(app.body['x-paperboat-person-id'], seen.me);
  assert.equal(app.body.cookie, undefined);
});

test('a link for one person, taken twice at the same moment, lets one in and tells the other it is used', async t => {
  const {a, ask, hostOf, invite} = await shared(t);
  const {code: linkCode} = await invite(await hostOf(a));
  const both = await Promise.all(['Ada', 'Jonas'].map(name => ask('/join', {json: {code: linkCode, name}})));
  assert.deepEqual(both.map(answer => answer.status).sort(), [200, 409]);
  const lost = both.find(answer => answer.status === 409)!;
  assert.deepEqual(lost.body, {state: 'used', for: 'guest', hub: {name: 'Furuta Lab'}, by: 'Mika'});
  assert.deepEqual(lost.cookies, []);
  assert.equal(a.people.people().length, 2);
  assert.deepEqual((await ask('/join/look', {json: {code: linkCode}})).body, lost.body);
});

test('whoever is in goes to the hub and the link stays unused; a host link makes a guest the host', async t => {
  const {a, ask, comeIn, hostOf, invite} = await shared(t);
  const mika = await hostOf(a);
  const one = await invite(mika);
  const ada = await comeIn(one.code, 'Ada');
  const other = await invite(mika);
  // her own used link, and one that is still open
  for (const linkCode of [one.code, other.code]) {
    const look = await ask('/join/look', {json: {code: linkCode}, cookie: ada});
    assert.deepEqual([look.body.state, look.body.here, look.body.url], ['open', true, '/h/a/']);
    const again = await ask('/join', {json: {code: linkCode}, cookie: ada});
    assert.deepEqual([again.status, again.body, again.cookies], [200, {url: '/h/a/'}, []]);
  }
  assert.equal(a.people.people().length, 2);
  assert.equal(a.people.invitations().length, 1);
  assert.equal(a.people.invitations()[0].looked, undefined); // nobody outside has seen it
  // a host link, opened where a guest is in: that browser is the host's from then on
  const link = a.people.hostLink().code;
  assert.equal((await ask('/join/look', {json: {code: link}, cookie: ada})).body.here, false);
  const host = await ask('/join', {json: {code: link, name: 'x'}, cookie: ada});
  assert.equal(host.status, 200);
  assert.deepEqual(
    a.people.people().map(p => [p.name, p.role, p.sessions.length]),
    [['Mika', 'host', 2]],
  );
  assert.equal((await ask('/h/a/auth/session', {cookie: ada})).status, 401);
});

test('an unknown code, one that ran out and one taken back are answered alike, and no answer tells whether a hub exists', async t => {
  const {a, ask, hostOf, invite, later} = await shared(t);
  const mika = await hostOf(a);
  const old = await invite(mika, {days: 1});
  const back = await invite(mika, {many: true});
  assert.equal(
    (await ask(`/h/a/auth/invitations/${back.id}`, {method: 'DELETE', cookie: mika, headers: {'content-type': 'application/json'}})).status,
    204,
  );
  const link = a.people.hostLink().code;
  later(86_400_000);
  const answers = [];
  for (const linkCode of ['AAAA-BBBB-CCCC', old.code, back.code, link, 'nonsense']) {
    const look = await ask('/join/look', {json: {code: linkCode}});
    const taken = await ask('/join', {json: {code: linkCode, name: 'Ada'}});
    answers.push([look.status, look.text, taken.status, taken.text]);
  }
  for (const answer of answers) assert.deepEqual(answer, [200, '{"state":"off"}', 409, '{"state":"off"}']);
  // a hub that has no developer code, and one that isn't there
  const form = 'application/x-www-form-urlencoded';
  const questions: [string, Ask][] = [
    ['malachite/', {headers: {accept: 'text/html'}}],
    ['', {headers: {accept: 'text/html'}}],
    ['auth/sign-in', {headers: {accept: 'text/html'}}],
    ['auth/sign-in', {body: String(new URLSearchParams({name: 'Ada', code})), headers: {'content-type': form}}],
    ['auth/sign-out', {method: 'POST'}],
    ['auth/leave', {json: {}}],
    ['auth/people', {}],
    ['auth/invitations', {json: {many: true, may: 'run', days: 1}}],
    ['auth/workspace', {method: 'POST'}],
    ['auth/session', {cookie: 'pb_b=made-up'}],
  ];
  const told = ({status, text, headers: {date, ...headers}, cookies}: Answer) => ({status, text, headers, cookies});
  for (const [path, how] of questions) {
    const there = told(await ask('/h/b/' + path, how));
    assert.deepEqual(there, told(await ask('/h/nothere/' + path, how)), path);
    assert.equal(there.status, 403, path);
  }
});

test("a guest can't make, change or read invitations, change a right or take somebody out, nor can another origin", async t => {
  const {a, ask, comeIn, hostOf, invite, people} = await shared(t);
  const mika = await hostOf(a);
  const many = await invite(mika, {many: true});
  const ada = await comeIn(many.code, 'Ada');
  await comeIn(many.code, 'Jonas');
  const [hostId, adaId, jonasId] = a.people.people().map(p => p.id);
  const before = JSON.stringify([a.people.people().map(p => [p.name, p.may]), a.people.invitations()]);
  const type = {'content-type': 'application/json'};
  const requests: [string, Ask][] = [
    ['invitations', {json: {many: true, may: 'run', days: null}}],
    [`invitations/${many.id}`, {method: 'PATCH', json: {may: 'run'}}],
    [`invitations/${many.id}`, {method: 'DELETE', headers: type}],
    [`people/${adaId}`, {method: 'PATCH', json: {may: 'run'}}],
    [`people/${jonasId}`, {method: 'DELETE', headers: type}],
    [`people/${hostId}`, {method: 'DELETE', headers: type}],
  ];
  // a header, a name or a query that says host is nobody's word
  const claims = {'x-paperboat-person-role': 'host', 'x-paperboat-person-id': hostId, 'x-paperboat-person-may': 'run'};
  for (const [path, how] of requests) {
    const answer = await ask(`/h/a/auth/${path}?role=host`, {...how, cookie: ada, headers: {...how.headers, ...claims}});
    assert.equal(answer.status, 403, path);
    // the host's own cookie, sent by a page of somewhere else, or with no word of where from
    for (const origin of ['https://other.invalid', 'null', undefined]) {
      const forged = await ask('/h/a/auth/' + path, {...how, cookie: mika, headers: {...how.headers, origin}});
      assert.equal(forged.status, 403, path + ' ' + origin);
    }
    // and without JSON, which a form of another page could not send
    const form = await ask('/h/a/auth/' + path, {...how, cookie: mika, headers: {'content-type': 'text/plain'}});
    assert.ok([400, 415].includes(form.status), path);
  }
  assert.equal((await people(ada)).invitations, undefined);
  assert.equal(JSON.stringify([a.people.people().map(p => [p.name, p.may]), a.people.invitations()]), before);
  assert.equal((await ask('/h/a/auth/people', {cookie: ada, headers: {origin: 'https://other.invalid'}})).status, 403);
  // the host is never changed or taken out
  assert.equal((await ask(`/h/a/auth/people/${hostId}`, {method: 'PATCH', cookie: mika, json: {may: 'edit'}})).status, 403);
  assert.equal((await ask(`/h/a/auth/people/${hostId}`, {method: 'DELETE', cookie: mika, headers: type})).status, 403);
  assert.equal((await ask('/h/a/auth/people/nobody', {method: 'DELETE', cookie: mika, headers: type})).status, 404);
  assert.equal((await ask('/h/a/auth/invitations/nothing', {method: 'PATCH', cookie: mika, json: {}})).status, 404);
  assert.equal((await ask(`/h/a/auth/people/${adaId}`, {method: 'PATCH', cookie: mika, json: {}})).status, 400);
  assert.equal((await ask('/h/a/auth/invitations', {cookie: mika, json: {many: true}})).status, 400);
  // the host of one hub is nobody in another
  assert.equal((await ask('/h/b/auth/people', {cookie: mika.replace('pb_a', 'pb_b')})).status, 403);
});

test('a body that is too large or not JSON is refused before it is read', async t => {
  const {a, ask, hostOf, port, origin} = await shared(t);
  const mika = await hostOf(a);
  /** Sends the head alone: an answer means that nothing of a body was waited for. */
  const head = (path: string, headers: http.OutgoingHttpHeaders) =>
    new Promise<number>((resolve, reject) => {
      const req = http.request({host, port, path, method: 'POST', headers: {host: new URL(origin).host, origin, ...headers}, agent: false});
      req.on('response', res => {
        resolve(res.statusCode!);
        res.resume();
        req.destroy();
      });
      req.on('error', reject).flushHeaders();
      setTimeout(() => reject(Error('waited for the body')), 2000).unref();
    });
  const json = 'application/json';
  for (const path of ['/join', '/join/look', '/h/a/auth/invitations']) {
    const cookie = mika;
    assert.equal(await head(path, {cookie, 'content-type': json, 'content-length': 16385}), 413, path);
    assert.equal(await head(path, {cookie, 'content-type': json, 'content-length': 1e12}), 413, path);
    assert.equal(await head(path, {cookie, 'content-type': json, 'transfer-encoding': 'chunked'}), 411, path);
    assert.equal(await head(path, {cookie, 'content-type': 'text/plain', 'content-length': 10}), 415, path);
    assert.equal(await head(path, {cookie, 'content-length': 10}), 415, path);
  }
  const type = {'content-type': json};
  for (const body of ['{', 'null', '[1]', '"code"', '{"code":1}', '{"code":"a","more":true}', '{"__proto__":{}}'])
    assert.equal((await ask('/join/look', {body, headers: type})).status, 400, body);
  assert.equal((await ask('/join/look', {body: JSON.stringify({code: 'x'.repeat(16000)}), headers: type})).status, 200);
});

test('ten wrong codes hold up only the address they came from', async t => {
  const {a, b, ask, server, signIn} = await shared(t);
  const proxy = await listen(t, server.proxied());
  const from = (address: string) => ({'x-forwarded-for': '203.0.113.9, ' + address});
  const wrong = (headers: http.OutgoingHttpHeaders, port?: number) => ask('/join/look', {json: {code: 'AAAA-BBBB-CCCC'}, headers, port});
  for (let i = 0; i < 10; i++) assert.equal((await wrong(from('198.51.100.1'), proxy)).status, 200);
  const held = await wrong(from('198.51.100.1'), proxy);
  assert.deepEqual([held.status, held.headers['retry-after'], held.text], [429, '1', '']);
  // whatever the code is, at this hub or another, and with the developer code
  const right = a.people.hostLink().code;
  for (const linkCode of [right, b.people.hostLink().code])
    assert.equal((await ask('/join', {json: {code: linkCode, name: 'Ada'}, headers: from('198.51.100.1'), port: proxy})).status, 429);
  const form = {'content-type': 'application/x-www-form-urlencoded'};
  const body = String(new URLSearchParams({name: 'Ada', code}));
  const waits = await ask('/h/a/auth/sign-in', {body, headers: {...form, ...from('198.51.100.1')}, port: proxy});
  assert.equal(waits.status, 429);
  assert.match(waits.text, /Please wait and try again/);
  assert.equal((await ask('/join/look', {json: {code: right}, headers: from('198.51.100.2'), port: proxy})).body.state, 'open');
  // not through the proxy, what a header says of the address counts for nothing
  for (let i = 0; i < 10; i++) assert.equal((await wrong(from('198.51.100.' + (10 + i)))).status, 200);
  assert.equal((await wrong(from('198.51.100.99'))).status, 429);
  await delay(1100);
  await signIn('Ada'); // the wait is short
});

test('ten wrong developer codes are counted with the links, and a right one never waits for another', async t => {
  const {ask, server} = await shared(t);
  const proxy = await listen(t, server.proxied());
  const form = 'application/x-www-form-urlencoded';
  const signIn = (address: string, typed: string) =>
    ask('/h/a/auth/sign-in', {
      body: String(new URLSearchParams({name: 'Ada', code: typed})),
      headers: {'content-type': form, 'x-forwarded-for': address},
      port: proxy,
    });
  for (let i = 0; i < 10; i++) assert.equal((await signIn('198.51.100.1', 'WRONG')).status, 401);
  assert.equal((await signIn('198.51.100.1', code)).status, 429);
  assert.equal((await signIn('198.51.100.2', code)).status, 303);
});

test('a name with the letters of a script tag is only text everywhere', async t => {
  const {a, b, ask, comeIn, hostOf, invite, people} = await shared(t);
  const tag = '<img src=x onerror=a>';
  const mika = await hostOf(a, tag);
  const guest = await comeIn((await invite(mika)).code, '"><script>');
  const listed = await people(guest);
  assert.deepEqual(
    listed.people.map((p: any) => p.name),
    ['img src=x onerror=a', '" script'],
  );
  for (const p of listed.people) assert.doesNotMatch(p.name, /[<>]/);
  const app = await ask('/h/a/malachite/', {cookie: guest});
  assert.doesNotMatch(app.body['x-paperboat-person-name'], /[<>"]/);
  // the one page that says names itself: the hub's and the host's
  const there = await hostOf(b, 'Mika');
  const ada = await comeIn((await invite(there, {}, 'b')).code, 'Ada');
  const adaId = b.people.people()[1].id;
  await ask('/h/b/auth/people/' + adaId, {method: 'DELETE', cookie: there, headers: {'content-type': 'application/json'}});
  const out = await ask('/h/b/malachite/', {cookie: ada.replace('pb_a', 'pb_b'), headers: {accept: 'text/html'}});
  assert.equal(out.status, 401);
  assert.match(out.text, /Rig &#60;Bench&#62;/);
  assert.doesNotMatch(out.text, /<Bench>/);
});

test('codes and tokens stand in no log, error or file in clear, but the invitations’ codes in people.json', async t => {
  const said: string[] = [];
  for (const name of ['log', 'error', 'warn', 'info'] as const)
    t.mock.method(console, name, (...all: unknown[]) => said.push(all.join(' ')));
  const {a, ask, comeIn, invite, signIn, home} = await shared(t);
  const link = a.people.hostLink().code;
  const mika = await comeIn(link, 'Mika');
  const open = await invite(mika, {many: true});
  const ada = await comeIn(open.code, 'Ada');
  const jonas = await signIn('Jonas');
  // and what is refused says nothing of what was sent
  const answers = [
    await ask('/join', {json: {code: link, name: 'Eve'}}),
    await ask('/join', {json: {code: open.code, name: ''}}),
    await ask('/join', {json: {code: open.code, name: 'Eve', extra: open.code}}),
    await ask('/h/a/auth/people', {cookie: 'pb_a=' + 'x'.repeat(43)}),
  ];
  const tokens = [mika, ada, jonas].map(cookie => cookie.slice('pb_a='.length));
  const secrets = [link, link.replaceAll('-', ''), ...tokens, code];
  for (const text of [...said, ...answers.map(answer => answer.text)])
    for (const secret of [...secrets, open.code]) assert.ok(!text.includes(secret), text);
  const files = readdirSync(home, {recursive: true, encoding: 'utf8'}).filter(name => statSync(join(home, name)).isFile());
  assert.deepEqual(files.sort(), [join('shared', 'a', 'people.json')]);
  const kept = readFileSync(join(home, files[0]), 'utf8');
  for (const secret of secrets) assert.ok(!kept.includes(secret));
  assert.ok(kept.includes(open.code));
  assert.equal(statSync(join(home, files[0])).mode & 0o777, 0o600);
});

test('somebody taken out loses what they have open and is told so; leaving ends one browser', async t => {
  const {a, ask, comeIn, hostOf, invite, people, stream, revoked, cookieOf} = await shared(t);
  const mika = await hostOf(a);
  const many = await invite(mika, {many: true});
  const ada = await comeIn(many.code, 'Ada');
  const jonas = await comeIn(many.code, 'Jonas');
  const theirs = await stream(ada),
    others = await stream(jonas);
  const session = (await ask('/h/a/malachite/', {cookie: ada})).body['x-paperboat-session-id'];
  const adaId = a.people.people()[1].id;
  const gone = await ask(`/h/a/auth/people/${adaId}`, {method: 'DELETE', cookie: mika, headers: {'content-type': 'application/json'}});
  assert.equal(gone.status, 204);
  await until(() => theirs.ended && revoked.filter(r => r.session === session).length === 2);
  assert.equal(others.ended, false);
  const page = await ask('/h/a/simplicial/', {cookie: ada, headers: {accept: 'text/html'}});
  assert.equal(page.status, 401);
  assert.match(page.text, /Mika has taken you out of this hub\./);
  assert.match(page.text, /To come back, ask for a new invitation\./);
  assert.deepEqual((await ask('/h/a/auth/people', {cookie: ada})).body, {gone: {by: 'Mika'}});
  // leaving: this browser's session, and a guest without another one leaves People
  const other = await comeIn(a.people.hostLink().code, 'x');
  const left = await ask('/h/a/auth/leave', {json: {}, cookie: jonas});
  assert.equal(left.status, 204);
  assert.deepEqual(
    left.cookies,
    ['/h/a/', '/join'].map(path => `pb_a=; Max-Age=0; HttpOnly; SameSite=Lax; Path=${path}`),
  );
  await until(() => others.ended);
  assert.equal((await ask('/h/a/auth/leave', {method: 'POST', cookie: other, headers: {'content-type': 'application/json'}})).status, 204);
  assert.deepEqual(
    (await people(mika)).people.map((p: any) => p.name),
    ['Mika'],
  );
  assert.equal((await ask('/h/a/auth/session', {cookie: other})).status, 401);
  assert.equal(cookieOf(left), 'pb_a=');
});

test('People says where somebody is, and no path that nobody else may read', async t => {
  const {a, ask, comeIn, hostOf, invite, people} = await shared(t);
  const mika = await hostOf(a);
  const ada = await comeIn((await invite(mika)).code, 'Ada');
  const window = (of: string, path: string) =>
    ask('/h/a/auth/workspace', {
      body: String(new URLSearchParams({window: `00000000-0000-0000-0000-00000000000${of}`, app: 'malachite', path})),
      headers: {'content-type': 'application/x-www-form-urlencoded'},
      cookie: ada,
    });
  for (const [of, path] of [
    ['1', 'notes/pendulum.md'],
    ['2', '.paperboat/hub.toml'],
    ['3', '../outside.md'],
    ['4', ''],
  ])
    assert.equal((await window(of, path)).status, 200);
  assert.deepEqual((await people(mika)).people[1].here, [
    {app: 'malachite', file: 'notes/pendulum.md'},
    {app: 'malachite', file: null},
  ]);
});

test('who came with the developer code is a person, leaves by signing out, and runs code only under --run-code', async t => {
  const {a, ask, people, signIn} = await shared(t, {runCode: true});
  const ada = await signIn('Ada');
  const [me] = (await people(ada)).people.filter((p: any) => p.id !== 'host');
  assert.deepEqual([me.name, me.role, me.may, me.color], ['Ada', 'guest', 'run', 2]);
  const out = await ask('/h/a/auth/sign-out', {method: 'POST', cookie: ada});
  assert.deepEqual([out.status, out.headers.location], [303, '/h/a/auth/sign-in']);
  assert.deepEqual(a.people.people(), []);
  const plain = await shared(t);
  await plain.signIn('Ada');
  assert.equal(plain.a.people.people()[0].may, 'edit');
});

test('a restart keeps everybody signed in; who came with a code goes when it has changed', async t => {
  const first = await shared(t, {runCode: true});
  const mika = await first.hostOf(first.a);
  const ada = await first.comeIn((await first.invite(mika)).code, 'Ada');
  const jonas = await first.signIn('Jonas');
  first.server.close();
  const again = await shared(t, {home: first.home});
  for (const [cookie, name] of [
    [mika, 'Mika'],
    [ada, 'Ada'],
    [jonas, 'Jonas'],
  ]) {
    const session = await again.ask('/h/a/auth/session', {cookie});
    assert.deepEqual([session.status, session.body.name], [200, name]);
  }
  // shared without --run-code this time
  assert.equal(again.a.people.people().find(p => p.name === 'Jonas')!.may, 'edit');
  const changed = await shared(t, {home: first.home, code: () => 'k'.repeat(25)});
  assert.equal((await changed.ask('/h/a/auth/session', {cookie: jonas})).status, 401);
  assert.equal((await changed.ask('/h/a/auth/session', {cookie: ada})).status, 200);
  assert.deepEqual(
    changed.a.people.people().map(p => p.name),
    ['Mika', 'Ada'],
  );
});

test("the host's own window has the host's requests through the share's socket", async t => {
  const {a, ask, comeIn, hostOf, server} = await shared(t);
  const dir = realpathSync(mkdtempSync(join(tmpdir(), 'door-')));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  const door = await openDoor({runtimeDir: dir, hub: 'a', root: dir});
  door.open({live: {malachite: ['md']}, ...server.door('a')});
  t.after(door.close);
  const own = (path: string, how: Ask = {}) => ask(path, {...how, socketPath: door.socket, headers: {origin: undefined, ...how.headers}});
  const listed = await own('/auth/people');
  assert.deepEqual([listed.body.me, listed.body.invitations], ['host', []]);
  assert.deepEqual(
    listed.body.people.map((p: any) => [p.id, p.name, p.role, p.may, p.color]),
    [['host', 'Mara Lind', 'host', 'run', 1]],
  );
  const made = await own('/auth/invitations', {json: {many: false, may: 'edit', days: 30}});
  assert.equal(made.status, 200);
  const ada = await comeIn(made.body.link.split('#')[1], 'Ada');
  const adaId = a.people.people()[0].id;
  assert.equal((await own('/auth/people/' + adaId, {method: 'PATCH', json: {may: 'run'}})).body.may, 'run');
  assert.equal((await own('/auth/people/' + adaId, {method: 'DELETE', headers: {'content-type': 'application/json'}})).status, 204);
  assert.equal((await ask('/h/a/auth/session', {cookie: ada})).status, 401);
  assert.equal((await own('/auth/leave', {json: {}})).status, 404);
  assert.equal((await own('/auth/session')).status, 404);
  // once a link has made somebody the host, the window is theirs: one person, not two
  await hostOf(a);
  const after = await own('/auth/people');
  assert.equal(after.body.me, a.people.host()!.id);
  assert.deepEqual(
    after.body.people.map((p: any) => p.name),
    ['Mika'],
  );
});

test('a hub can be added and taken away while the gateway listens', async t => {
  const {a, ask, hostOf, server, stream, home} = await shared(t);
  const mika = await hostOf(a);
  const open = await stream(mika);
  server.remove('a');
  await until(() => open.ended);
  assert.equal((await ask('/h/a/auth/session', {cookie: mika})).status, 403);
  assert.equal((await ask('/join/look', {json: {code: a.people.hostLink().code}})).body.state, 'off');
  assert.equal(digest(mika.slice(5)).length, 43);
  server.add({...a, people: PeopleStore.open(home, 'a')});
  assert.equal((await ask('/h/a/auth/session', {cookie: mika})).status, 200);
  assert.throws(() => server.add(a), /Invalid hub/);
});

test('over https the cookie is Secure, and the link says so', async t => {
  const origin = 'https://lab.example';
  const {a, ask} = await shared(t, {origin});
  const joined = await ask('/join', {json: {code: a.people.hostLink().code, name: 'Mika'}});
  assert.equal(joined.status, 200);
  assert.ok(joined.cookies.every(cookie => cookie.endsWith('; Secure')));
  const made = await ask('/h/a/auth/invitations', {cookie: joined.cookies[0].split(';')[0], json: {many: true, may: 'edit', days: 1}});
  assert.ok(made.body.link.startsWith(origin + '/join#'));
});
