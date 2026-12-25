// A hub shared with links, through the gateway: the page of a link, who may ask what about the people, and what nobody
// learns or gets. The hubs are made up.
import {test} from 'node:test';
import assert from 'node:assert/strict';
import {mkdtempSync, readdirSync, readFileSync, realpathSync, rmSync, statSync} from 'node:fs';
import http from 'node:http';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {runInNewContext} from 'node:vm';
import {openDoor} from '@paperboatlab/collab/share';
import {digest, PeopleStore} from '../src/people.ts';
import {code, listen, shared, until, type Answer, type Ask} from './shared-hub.ts';

const host = '127.0.0.1';

test('the page of a link is one page for every code, and says nothing of any hub', async t => {
  const {ask} = await shared(t);
  const page = await ask('/join');
  assert.equal(page.status, 200);
  assert.equal(page.headers['cache-control'], 'no-store');
  assert.match(String(page.headers['content-security-policy']), /default-src 'none'.*script-src 'sha256-/);
  assert.doesNotMatch(page.text, /Furuta|Rig|Mara/);
  assert.equal((await ask('/join?code=anything')).text, page.text);
  assert.equal((await ask('/join', {method: 'HEAD'})).status, 200);
  assert.equal((await ask('/join', {headers: {origin: 'https://other.invalid'}})).status, 403);
  assert.equal((await ask('/join', {headers: {host: 'other.invalid'}})).status, 403);
  assert.equal((await ask('/join/look')).status, 405);
});

test('a host link makes the host and an invitation a guest, each with a cookie for the hub and for the page', async t => {
  const {a, ask, comeIn, invite, people, origin} = await shared(t, {runCode: true});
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
  assert.deepEqual((await ask('/h/a/auth/session', {cookie: mika})).body, {
    actor: a.people.host()!.id,
    name: 'Mika',
    color: 1,
    role: 'host',
    may: 'run',
  });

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
  // their own used link, and one that is still open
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

test('wrong codes from one IPv6 network are counted together', async t => {
  const {ask, server} = await shared(t);
  const proxy = await listen(t, server.proxied());
  const wrong = async (address: string) =>
    (await ask('/join/look', {json: {code: 'AAAA-BBBB-CCCC'}, headers: {'x-forwarded-for': address}, port: proxy})).status;
  for (let i = 0; i < 10; i++) assert.equal(await wrong(`2001:db8:1:2::${i + 1}`), 200);
  assert.equal(await wrong('2001:DB8:0001:0002:ffff:ffff:ffff:ffff'), 429);
  assert.equal(await wrong('2001:db8:1:3::1'), 200);
  // an IPv4 address written as an IPv6 one is counted as itself
  for (let i = 0; i < 10; i++) assert.equal(await wrong('::ffff:198.51.100.7'), 200);
  assert.equal(await wrong('198.51.100.7'), 429);
  assert.equal(await wrong('::ffff:198.51.100.8'), 200);
});

test('a websocket as the first use of a day leaves the cookie its days for the next answer', async t => {
  const at = await shared(t);
  const mika = await at.hostOf(at.a);
  at.later(86_400_000 + 1000);
  await new Promise<void>(resolve => {
    const headers = {cookie: mika, host: new URL(at.origin).host, origin: at.origin, connection: 'Upgrade', upgrade: 'websocket'};
    http
      .get({host, port: at.port, path: '/h/a/malachite/api/live/socket?window=abcdefgh', headers, agent: false})
      .on('error', () => {})
      .once('close', () => resolve());
  });
  const next = await at.ask('/h/a/auth/session', {cookie: mika});
  assert.equal(next.status, 200);
  assert.match(next.cookies[0] ?? '', /Max-Age=34560000/);
  assert.deepEqual((await at.ask('/h/a/auth/session', {cookie: mika})).cookies, []);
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

test('the page of a link keeps the code through a reload, out of the address bar', async t => {
  const script = /<script>([\s\S]*)<\/script>/.exec((await (await shared(t)).ask('/join')).text)![1];
  // what stays of a tab through a reload: its history entry
  const tab = {state: null as unknown, address: ''};
  let reply = {status: 200, said: {state: 'off'} as object};
  async function open(hash: string) {
    const asked: unknown[] = [];
    const elements = new Map<string, any>();
    const el = (id: string) => elements.get(id) ?? elements.set(id, {focus() {}}).get(id);
    const location = {hash, replace() {}, assign() {}, reload() {}};
    runInNewContext(script, {
      location,
      history: {
        get state() {
          return tab.state;
        },
        replaceState(state: unknown, _: string, address: string) {
          tab.state = structuredClone(state);
          tab.address = address;
          location.hash = '';
        },
      },
      addEventListener() {},
      document: {getElementById: el},
      fetch: async (path: string, how: {body: string}) => {
        asked.push([path, JSON.parse(how.body).code]);
        return {status: reply.status, json: async () => reply.said};
      },
    });
    await delay(0);
    return {asked, el};
  }
  assert.deepEqual((await open('#ABCD-EFGH-JKMN')).asked, [['/join/look', 'ABCD-EFGH-JKMN']]);
  assert.equal(tab.address, '/join');
  assert.deepEqual((await open('')).asked, [['/join/look', 'ABCD-EFGH-JKMN']]);
  // a sign-in the hub can't keep has its own sentence on the page, and only a name that isn't one asks for a name
  const {el} = await open('');
  for (const [status, said, sentence] of [
    [500, {error: 'unwritten'}, "This hub can't keep your sign-in right now. Tell the person who shares it."],
    [503, {}, "This hub isn't reachable right now. Try again in a moment."],
    [400, {error: 'name'}, 'Enter your name.'],
    [400, {}, 'That did not work. Try again.'],
  ] as const) {
    reply = {status, said};
    await el('form').onsubmit({preventDefault() {}});
    assert.equal(el('more').textContent, sentence);
  }
  // a tab that never had a code asks nothing
  tab.state = null;
  assert.deepEqual((await open('')).asked, []);
});

test('a code of a hub whose folder is not that hub just now is not a wrong one', async t => {
  let moved = true;
  const {a, ask} = await shared(t, {a: () => ({locked: () => moved})});
  const {code: link} = a.people.hostLink();
  for (let i = 0; i < 12; i++) {
    const reply = await ask('/join/look', {json: {code: link}});
    assert.deepEqual([reply.status, reply.headers['retry-after']], [503, '10']);
  }
  assert.equal((await ask('/join/ticket', {json: {code: link}})).status, 503);
  moved = false;
  assert.equal((await ask('/join/look', {json: {code: link}})).body.state, 'open');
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

test('a ticket stands for the code in a link that opens the app: once, for a minute, with the name typed', async t => {
  const {a, ask, hostOf, invite, people} = await shared(t);
  const mika = await hostOf(a);
  const {code: link} = await invite(mika);
  const ticket = async (name?: string) => (await ask('/join/ticket', {json: {code: link, name}})).body.ticket as string;
  const redeem = (of: string) => ask('/join/code', {json: {ticket: of}});
  const first = await ticket(' Ada  Obi ');
  assert.match(first, /^[A-Za-z0-9_-]{22}$/);
  const got = await redeem(first);
  assert.deepEqual([got.status, got.body, got.headers['cache-control']], [200, {code: link, name: 'Ada Obi'}, 'no-store']);
  const again = await redeem(first);
  assert.deepEqual([again.status, again.body], [410, {state: 'off'}]);
  // without a name, and with one that is none
  for (const name of [undefined, '  ']) assert.deepEqual((await redeem(await ticket(name))).body, {code: link});
  // handing the code to an app is no look at the link
  assert.equal((await people(mika)).invitations[0].looked, false);
  const old = await ticket();
  const real = Date.now.bind(Date);
  t.mock.method(Date, 'now', () => real() + 61_000);
  assert.equal((await redeem(old)).status, 410);
});

test('only so many tickets are kept: the oldest goes', async t => {
  const {a, ask, hostOf, invite} = await shared(t);
  const {code: link} = await invite(await hostOf(a), {many: true});
  const tickets: string[] = [];
  for (let i = 0; i <= 1000; i++) tickets.push((await ask('/join/ticket', {json: {code: link}})).body.ticket);
  const status = async (ticket: string) => (await ask('/join/code', {json: {ticket}})).status;
  assert.deepEqual([await status(tickets[0]), await status(tickets[1]), await status(tickets[1000])], [410, 200, 200]);
});

test('a ticket is given only for a link that lets one in, and what is wrong counts as a wrong code', async t => {
  const {a, ask, comeIn, hostOf, invite} = await shared(t);
  const mika = await hostOf(a);
  const {code: link} = await invite(mika);
  const ada = await comeIn(link, 'Ada');
  const tried = (json: object, more: {cookie?: string; headers?: Record<string, string>} = {}) => ask('/join/ticket', {json, ...more});
  // used: what a look says. Who is in may open it in the app all the same.
  assert.deepEqual((await tried({code: link})).body, {state: 'used', for: 'guest', hub: {name: 'Furuta Lab'}, by: 'Mika'});
  assert.ok((await tried({code: link}, {cookie: ada})).body.ticket);
  assert.deepEqual((await tried({code: 'AAAA-AAAA-AAAA'})).body, {state: 'off'});
  // refused as the other requests are, before anything is counted
  const other = {origin: 'https://other.invalid'};
  assert.equal((await tried({code: link}, {headers: other})).status, 403);
  assert.equal((await ask('/join/code', {json: {ticket: 'x'}, headers: other})).status, 403);
  const form = {body: 'ticket=x', headers: {'content-type': 'application/x-www-form-urlencoded'}};
  assert.equal((await ask('/join/code', form)).status, 415);
  assert.equal((await ask('/join/code', {json: {ticket: 'x', code: link}})).status, 400);
  assert.equal((await ask('/join/ticket')).status, 405);
  // the wrong code above and nine wrong tickets are ten: now this address waits
  for (let i = 0; i < 9; i++) assert.equal((await ask('/join/code', {json: {ticket: 'x'.repeat(22)}})).status, 410);
  assert.equal((await ask('/join/code', {json: {ticket: 'x'.repeat(22)}})).status, 429);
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
  // a ticket too, which is kept in memory alone
  const {ticket} = (await ask('/join/ticket', {json: {code: open.code}})).body;
  assert.equal((await ask('/join/code', {json: {ticket}})).status, 200);
  answers.push(await ask('/join/code', {json: {ticket}}));
  const tokens = [mika, ada, jonas].map(cookie => cookie.slice('pb_a='.length));
  const secrets = [link, link.replaceAll('-', ''), ...tokens, code, ticket];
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
  assert.deepEqual([gone.status, gone.body.invitation.id], [200, many.id]);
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

test('a restart keeps everybody signed in; who came with a code goes when it or what it lets one do has changed', async t => {
  const first = await shared(t, {runCode: true});
  const mika = await first.hostOf(first.a);
  const ada = await first.comeIn((await first.invite(mika)).code, 'Ada');
  const jonas = await first.signIn('Jonas');
  const signedIn = async (at: typeof first, cookie: string) => (await at.ask('/h/a/auth/session', {cookie})).body?.name;
  first.server.close();
  const again = await shared(t, {home: first.home, runCode: true});
  assert.deepEqual(await Promise.all([mika, ada, jonas].map(cookie => signedIn(again, cookie))), ['Mika', 'Ada', 'Jonas']);
  // shared without --run-code this time: who came with the code signs in again, and is given what it gives now
  const without = await shared(t, {home: first.home});
  assert.deepEqual(await Promise.all([mika, ada, jonas].map(cookie => signedIn(without, cookie))), ['Mika', 'Ada', undefined]);
  const back = await without.signIn('Jonas');
  assert.equal(without.a.people.people().find(p => p.name === 'Jonas')!.may, 'edit');
  // and with it again: a session made without it is over too
  const on = await shared(t, {home: first.home, runCode: true});
  assert.equal(await signedIn(on, back), undefined);
  const after = await shared(t, {home: first.home});
  const still = await after.signIn('Jonas');
  const changed = await shared(t, {home: first.home, code: () => 'k'.repeat(25)});
  assert.equal(await signedIn(changed, still), undefined);
  assert.equal(await signedIn(changed, ada), 'Ada');
  assert.deepEqual(
    changed.a.people.people().map(p => p.name),
    ['Mika', 'Ada'],
  );
});

test('while the developer code can’t be read, who came with it is refused and stays in People', async t => {
  let readable = true;
  const at = await shared(t, {
    code: () => {
      if (!readable) throw Error('EIO');
      return code;
    },
  });
  const mika = await at.hostOf(at.a);
  const jonas = await at.signIn('Jonas');
  const open = await at.stream(jonas);
  const status = async (cookie: string) => (await at.ask('/h/a/auth/session', {cookie})).status;
  readable = false;
  assert.equal(await status(jonas), 401);
  await until(() => open.ended);
  assert.equal(await status(mika), 200);
  assert.deepEqual(
    (await at.people(mika)).people.map((p: any) => p.name),
    ['Mika', 'Jonas'],
  );
  assert.match(readFileSync(join(at.home, 'shared/a/people.json'), 'utf8'), /Jonas/);
  readable = true;
  assert.equal(await status(jonas), 200);
});

test('a session that is over is refused, also where that can’t be written down', async t => {
  const said: string[] = [];
  t.mock.method(console, 'error', (...all: unknown[]) => said.push(all.join(' ')));
  let current = code;
  const at = await shared(t, {code: () => current});
  const mika = await at.hostOf(at.a);
  const link = (await at.invite(mika, {many: true})).code;
  const ada = await at.comeIn(link, 'Ada');
  const ada2 = await at.comeIn(link, 'Lea');
  const out = await at.signIn('Jonas');
  const week = await at.signIn('Kim');
  const real = Date.now.bind(Date);
  let ahead = 0;
  t.mock.method(Date, 'now', () => real() + ahead);
  const status = async (cookie: string) => (await at.ask('/h/a/auth/session', {cookie})).status;
  at.unwritable();
  // signed out, and left: said not to be written down, and over all the same
  const left = await at.ask('/h/a/auth/sign-out', {method: 'POST', cookie: out});
  assert.deepEqual([left.status, left.body], [500, {error: 'unwritten'}]);
  assert.match(left.cookies[0], /Max-Age=0/);
  assert.equal(await status(out), 401);
  const gone = await at.ask('/h/a/auth/leave', {method: 'POST', cookie: ada2, headers: {'content-type': 'application/json'}});
  assert.deepEqual([gone.status, gone.body], [500, {error: 'unwritten'}]);
  assert.match(gone.cookies[0], /Max-Age=0/);
  assert.equal(await status(ada2), 401);
  // a week after the developer code
  assert.equal(await status(week), 200);
  ahead = 8 * 86_400_000;
  assert.equal(await status(week), 401);
  assert.equal(await status(ada), 200);
  // 400 days with nobody using it
  at.later(401 * 86_400_000);
  assert.equal(await status(ada), 401);
  assert.equal(said.length, 1);
});

test('who came with a developer code that has changed is refused, also where that can’t be written down', async t => {
  t.mock.method(console, 'error', () => {});
  let current = code;
  const at = await shared(t, {code: () => current});
  await at.hostOf(at.a);
  const jonas = await at.signIn('Jonas');
  at.unwritable();
  current = 'k'.repeat(25);
  assert.equal((await at.ask('/h/a/auth/session', {cookie: jonas})).status, 401);
});

test('a change that can’t be written down says so, and nothing of it is half done', async t => {
  const said: string[] = [];
  t.mock.method(console, 'error', (...all: unknown[]) => said.push(all.join(' ')));
  const at = await shared(t);
  const mika = await at.hostOf(at.a);
  const {code: linked, id} = await at.invite(mika);
  const jonas = await at.signIn('Jonas');
  const before = (await at.people(mika)).people.map((p: any) => p.name);
  const mend = at.unwritable();
  const sentence = 'This hub can&#39;t keep your sign-in right now. Tell the person who shares it.';
  // a link: looked at and joined
  const look = await at.ask('/join/look', {json: {code: linked}});
  assert.deepEqual([look.status, look.body.state], [200, 'open']);
  const join = await at.ask('/join', {json: {code: linked, name: 'Ada'}});
  assert.deepEqual([join.status, join.body, join.cookies], [500, {error: 'unwritten'}, []]);
  // the developer code, also by somebody who is in: they stay who they were
  const signIn = await at.ask('/h/a/auth/sign-in', {
    body: String(new URLSearchParams({name: 'Kim', code})),
    cookie: jonas,
    headers: {'content-type': 'application/x-www-form-urlencoded'},
  });
  assert.equal(signIn.status, 500);
  assert.ok(signIn.text.includes(sentence) || signIn.text.includes(sentence.replace('&#39;', "'")), signIn.text);
  assert.equal(signIn.cookies.length, 0);
  assert.equal((await at.ask('/h/a/auth/session', {cookie: jonas})).status, 200);
  // what the host changes
  for (const [method, path, json] of [
    ['POST', '/h/a/auth/invitations', {many: true, may: 'edit', days: 7}],
    ['DELETE', '/h/a/auth/invitations/' + id, undefined],
  ] as const) {
    const reply = await at.ask(path, {method, json, cookie: mika, headers: {'content-type': 'application/json'}});
    assert.deepEqual([method, reply.status, reply.body], [method, 500, {error: 'unwritten'}]);
  }
  assert.equal(said.length, 1);
  mend();
  assert.deepEqual(
    (await at.people(mika)).people.map((p: any) => p.name),
    before,
  );
  await at.comeIn(linked, 'Ada');
});

test('taking out who came with a link for several names that link, while it still lets people in', async t => {
  const at = await shared(t);
  const mika = await at.hostOf(at.a);
  const several = await at.invite(mika, {many: true});
  await at.comeIn(several.code, 'Ada');
  await at.comeIn((await at.invite(mika)).code, 'Jonas');
  await at.signIn('Kim');
  await at.comeIn(several.code, 'Lea');
  const change = {cookie: mika, method: 'DELETE', headers: {'content-type': 'application/json'}};
  const remove = async (name: string) => {
    const id = (await at.people(mika)).people.find((p: any) => p.name === name).id;
    return at.ask('/h/a/auth/people/' + id, change);
  };
  const first = await remove('Ada');
  const listed = (await at.people(mika)).invitations.find((i: any) => i.id === several.id);
  assert.deepEqual([first.status, first.body], [200, {invitation: listed}]);
  // a link for one, and the developer code, let nobody back in this way
  assert.equal((await remove('Jonas')).status, 204);
  assert.equal((await remove('Kim')).status, 204);
  assert.equal((await at.ask('/h/a/auth/invitations/' + several.id, change)).status, 204);
  assert.equal((await remove('Lea')).status, 204);
});

test('the host is told with which invitation somebody came, while there is that invitation', async t => {
  const at = await shared(t);
  const mika = await at.hostOf(at.a);
  const single = await at.invite(mika);
  const several = await at.invite(mika, {many: true});
  const ada = await at.comeIn(single.code, 'Ada');
  await at.comeIn(several.code, 'Jonas');
  await at.signIn('Kim');
  const rows = async (cookie: string) => (await at.people(cookie)).people as {id: string; name: string; came?: string}[];
  const came = async () => (await rows(mika)).map(p => [p.name, p.came]);
  assert.deepEqual(await came(), [
    ['Mika', undefined],
    ['Ada', single.id],
    ['Jonas', several.id],
    ['Kim', undefined],
  ]);
  // a link for one that was used is no longer listed, and is still what they came with
  assert.deepEqual(
    (await at.people(mika)).invitations.map((i: any) => i.id),
    [several.id],
  );
  // for the host alone
  assert.deepEqual(
    (await rows(ada)).filter(p => 'came' in p),
    [],
  );
  const adaId = (await rows(mika))[1].id;
  const changed = await at.ask('/h/a/auth/people/' + adaId, {method: 'PATCH', cookie: mika, json: {may: 'run'}});
  assert.equal(changed.body.came, single.id);
  // gone once it is taken back, and once it ran out
  await at.ask('/h/a/auth/invitations/' + several.id, {method: 'DELETE', cookie: mika, headers: {'content-type': 'application/json'}});
  assert.deepEqual((await came())[2], ['Jonas', undefined]);
  at.later(8 * 86_400_000);
  assert.deepEqual((await came())[1], ['Ada', undefined]);
});

test("the host's own window has the host's requests through the share's socket", async t => {
  const {a, ask, comeIn, hostOf, server} = await shared(t, {runCode: true});
  const dir = realpathSync(mkdtempSync(join(tmpdir(), 'door-')));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  const door = await openDoor({runtimeDir: dir, hub: 'a', root: dir});
  door.open({live: {malachite: ['md']}, ...server.door('a')});
  t.after(door.close);
  const own = (path: string, how: Ask = {}) => ask(path, {...how, socketPath: door.socket, headers: {origin: undefined, ...how.headers}});
  const listed = await own('/auth/people');
  assert.deepEqual([listed.body.me, listed.body.invitations], ['host', []]);
  assert.equal(listed.headers['cache-control'], 'no-store');
  assert.deepEqual(
    listed.body.people.map((p: any) => [p.id, p.name, p.role, p.may, p.color]),
    [['host', 'Mara Lind', 'host', 'run', 1]],
  );
  const made = await own('/auth/invitations', {json: {many: false, may: 'edit', days: 30}});
  assert.deepEqual([made.status, made.headers['cache-control']], [200, 'no-store']);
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
