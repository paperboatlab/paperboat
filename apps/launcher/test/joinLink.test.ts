// Links of invitations (electron/joinLink.ts, electron/join.ts): what is taken for a link, and that nothing joins without
// a press on Join.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import type {RemoteHubConnection} from '@paperboat/client';
import {createInvitations, makeHub, type Answer, type Deps, type Invitation} from '../electron/join.ts';
import {appLink, isAppLink, pageLink, withoutLinks} from '../electron/joinLink.ts';

const TICKET = 'abcdefghijklmnopqrstuv';
const CODE = 'ABCD-EFGH-JKMN';

test('a link of the app is the address of a server and a ticket, and nothing else', () => {
  assert.deepEqual(appLink(`paperboat://join/lab.example.org#${TICKET}`), {origin: 'https://lab.example.org', ticket: TICKET});
  assert.deepEqual(appLink(`paperboat://join/lab.example.org:8443#${TICKET}`), {origin: 'https://lab.example.org:8443', ticket: TICKET});
  assert.deepEqual(appLink(`paperboat://join/LAB.example.org:443#${TICKET}`), {origin: 'https://lab.example.org', ticket: TICKET});
  assert.deepEqual(appLink(`paperboat://join/[::1]:8443#${TICKET}`), {origin: 'https://[::1]:8443', ticket: TICKET});
  for (const bad of [
    `paperboat://join/lab.example.org`,
    `paperboat://join/lab.example.org#short`,
    `paperboat://join/lab.example.org#${TICKET} --open http://127.0.0.1:1/`,
    `paperboat://join/user@lab.example.org#${TICKET}`,
    `paperboat://join/lab.example.org/h/x#${TICKET}`,
    `paperboat://join/lab.example.org?x#${TICKET}`,
    `paperboat://join/lab%2eexample.org#${TICKET}`,
    `paperboat://join/0x7f.1#${TICKET}`, // another spelling of an address
    `paperboat://join/lab.example.org:99999#${TICKET}`,
    `paperboat://open/lab.example.org#${TICKET}`,
    `paperboat://join/lab.example.org#${TICKET}#more`,
    `http://lab.example.org#${TICKET}`,
    `file:///etc/passwd`,
  ])
    assert.equal(appLink(bad), null, bad);
  assert.ok(isAppLink('PAPERBOAT://anything'));
  assert.ok(!isAppLink('/home/x/paperboat.pbr'));
  assert.deepEqual(withoutLinks(['.', `paperboat://join/lab.example.org#${TICKET}`, '--page', 'console']), ['.', '--page', 'console']);
});

test('an app link of another computer of the network is asked over plain http', () => {
  for (const [host, origin] of [
    ['furuta.local:30470', 'http://furuta.local:30470'],
    ['192.168.1.5:30470', 'http://192.168.1.5:30470'],
    ['[fd00::5]:30470', 'http://[fd00::5]:30470'],
    // this computer, and every address beyond the network, over https
    ['127.0.0.1:8443', 'https://127.0.0.1:8443'],
    ['localhost:8443', 'https://localhost:8443'],
    ['192.169.0.1', 'https://192.169.0.1'],
    ['furuta.local.example.org', 'https://furuta.local.example.org'],
  ])
    assert.deepEqual(appLink(`paperboat://join/${host}#${TICKET}`), {origin, ticket: TICKET}, host);
});

test("an invitation's own address is taken from the field, over http on the computer's own network only", () => {
  assert.deepEqual(pageLink(`  https://lab.example.org/join#${CODE} `), {origin: 'https://lab.example.org', code: CODE});
  assert.deepEqual(pageLink(`http://furuta.local:30470/join#${CODE}`), {origin: 'http://furuta.local:30470', code: CODE});
  assert.deepEqual(pageLink(`http://10.0.0.7:30470/join#${CODE}`), {origin: 'http://10.0.0.7:30470', code: CODE});
  for (const bad of [
    `http://lab.example.org/join#${CODE}`,
    `https://lab.example.org/h/lab`,
    `https://lab.example.org/join`,
    `https://lab.example.org/join#nope`,
    `https://me:pw@lab.example.org/join#${CODE}`,
    `https://lab.example.org/join?code=${CODE}#${CODE}`,
    'lab.example.org',
  ])
    assert.equal(pageLink(bad), null, bad);
});

/** A server and the window around the invitations. */
function around(
  answers: (url: string, body: any, partition: string) => Answer,
  saved: RemoteHubConnection[] = [],
  /** What a saved hub's sign-in is answered when its session is asked for. */
  session: () => number = () => 401,
) {
  const asked: {partition: string; url: string; body: unknown}[] = [];
  const shown: (Invitation | null)[] = [];
  const opened: string[] = [];
  const forgot: string[] = [];
  const kept: {url: string; name: string; partition: string}[] = [];
  const deps: Deps = {
    post: async (partition, url, body) => (asked.push({partition, url, body}), answers(url, body, partition)),
    get: async (partition, url) => (asked.push({partition, url, body: undefined}), session()),
    saved: () => saved,
    partitionOf: hub => `persist:remote-hub-${hub.id}`,
    keep: async (hub, partition) => (kept.push({...hub, partition}), {id: 'new', hubId: 'lab', lastConnectedAt: '', ...hub}),
    open: hub => void opened.push(hub.url),
    forget: partition => void forgot.push(partition),
    show: invitation => void shown.push(invitation),
  };
  return {invitations: createInvitations(deps), asked, shown, opened, forgot, kept};
}
const link = {origin: 'https://lab.example.org', ticket: TICKET};
const good = (url: string): Answer => {
  if (url.endsWith('/join/code')) return {status: 200, data: {code: CODE, name: 'Tom'}};
  if (url.endsWith('/join/look'))
    return {status: 200, data: {state: 'open', for: 'guest', hub: {name: 'Rig Bench'}, by: 'Ada', here: false}};
  return {status: 200, data: {url: '/h/lab/'}};
};
const joins = (asked: {url: string}[]) => asked.filter(a => new URL(a.url).pathname === '/join').length;

test('a link asks first: nothing is joined, and neither the code nor the ticket reaches the window', async () => {
  const {invitations, asked, shown, kept, opened} = around(good);
  await invitations.follow(link);
  const view = invitations.current()!;
  assert.deepEqual(view, {
    id: 1,
    host: 'lab.example.org',
    busy: false,
    name: 'Tom',
    hub: 'Rig Bench',
    by: 'Ada',
    forHost: false,
    error: undefined,
  });
  assert.equal(joins(asked), 0);
  assert.equal(kept.length + opened.length, 0);
  assert.doesNotMatch(JSON.stringify(shown), new RegExp(`${CODE}|${TICKET}`));
  // Join: the name that stands in the field, and only now
  await invitations.join(view.id, 'Tom B');
  assert.equal(joins(asked), 1);
  assert.deepEqual(asked.at(-1), {partition: 'invitation-1', url: 'https://lab.example.org/join', body: {code: CODE, name: 'Tom B'}});
  assert.deepEqual(kept, [{url: 'https://lab.example.org/h/lab', name: 'Rig Bench', partition: 'invitation-1'}]);
  assert.deepEqual(opened, ['https://lab.example.org/h/lab']);
  assert.equal(invitations.current(), null);
});

test('in the hub already: it opens, and the link stays unused', async () => {
  const saved = [
    {id: 'other', url: 'https://else.example.org/h/lab', hubId: 'lab', name: 'Elsewhere', lastConnectedAt: ''},
    {id: 'rig', url: 'https://lab.example.org/h/rig', hubId: 'rig', name: 'Rig', lastConnectedAt: ''},
    {id: 'mine', url: 'https://lab.example.org/h/lab', hubId: 'lab', name: 'Lab', lastConnectedAt: ''},
  ];
  const {invitations, asked, opened} = around(
    (url, _body, partition) =>
      partition === 'persist:remote-hub-mine' ? {status: 200, data: {state: 'open', here: true, url: '/h/lab/'}} : good(url),
    saved,
  );
  await invitations.follow(link);
  assert.deepEqual(opened, ['https://lab.example.org/h/lab']);
  assert.equal(invitations.current(), null);
  assert.equal(joins(asked), 0);
  // no hub of another server was asked with anything
  assert.ok(!asked.some(a => a.partition === 'persist:remote-hub-other'));
  assert.ok(asked.every(a => new URL(a.url).origin === 'https://lab.example.org'));
});

test('a link that lets nobody in says which, and Join does nothing', async () => {
  for (const [answer, over] of [
    [{status: 200, data: {state: 'off'}}, 'off'],
    [{status: 200, data: {state: 'used', for: 'guest', hub: {name: 'Rig Bench'}, by: 'Ada'}}, 'used'],
  ] as const) {
    const {invitations, asked} = around(url => (url.endsWith('/join/look') ? answer : good(url)));
    await invitations.follow(link);
    assert.equal(invitations.current()!.over, over);
    await invitations.join(invitations.current()!.id, 'Tom');
    assert.equal(joins(asked), 0);
  }
  const old = around(url => (url.endsWith('/join/code') ? {status: 410, data: {state: 'off'}} : good(url)));
  await old.invitations.follow(link);
  assert.equal(old.invitations.current()!.over, 'old');
});

test('what stops a Join for now is said, and the form stays', async () => {
  for (const [answer, error] of [
    [{status: 400, data: {error: 'name'}}, 'name'],
    [{status: 429, data: undefined}, 'wait'],
    [{status: 503, data: undefined}, 'away'],
    [{status: 0, data: undefined}, 'unreached'],
    [{status: 500, data: {error: 'unwritten'}}, 'unwritten'],
    [{status: 200, data: {url: 'https://evil.example/h/x/'}}, 'failed'],
    [{status: 200, data: {url: '//evil.example/'}}, 'failed'],
  ] as const) {
    const {invitations, kept} = around(url => (new URL(url).pathname === '/join' ? answer : good(url)));
    await invitations.follow(link);
    await invitations.join(1, 'Tom');
    assert.equal(invitations.current()!.error, error);
    assert.equal(invitations.current()!.over, undefined);
    assert.equal(kept.length, 0);
  }
  const full = around(url => (new URL(url).pathname === '/join' ? {status: 409, data: {state: 'full'}} : good(url)));
  await full.invitations.follow(link);
  await full.invitations.join(1, 'Tom');
  assert.equal(full.invitations.current()!.over, 'full');
});

test('a server that is not reached is asked again on Try again, with the same ticket once', async () => {
  let reached = false;
  const {invitations, asked} = around(url => (reached ? good(url) : {status: 0, data: undefined}));
  await invitations.follow(link);
  assert.equal(invitations.current()!.error, 'unreached');
  await invitations.join(1, 'Tom'); // nothing was described: no Join
  assert.equal(joins(asked), 0);
  reached = true;
  await invitations.retry(1);
  assert.equal(invitations.current()!.hub, 'Rig Bench');
});

test('Cancel forgets the invitation, and another link takes its place', async () => {
  const {invitations, forgot, shown} = around(good);
  await invitations.follow(link);
  invitations.cancel(1);
  assert.equal(invitations.current(), null);
  assert.equal(shown.at(-1), null);
  assert.deepEqual(forgot, ['invitation-1']);
  await invitations.follow(link);
  await invitations.follow({origin: 'https://two.example.org', code: CODE});
  assert.equal(invitations.current()!.host, 'two.example.org');
  assert.deepEqual(forgot, ['invitation-1', 'invitation-2']);
  invitations.cancel(2); // an old one
  assert.ok(invitations.current());
});

const bench = {id: 'mine', url: 'https://lab.example.org/h/lab', hubId: 'lab', name: 'My bench', lastConnectedAt: ''};

test('a saved hub\'s sign-in that isn\'t answered is no "no": it is said, and nothing is joined', async () => {
  for (const [status, error] of [
    [429, 'wait'],
    [503, 'away'],
    [0, 'unreached'],
  ] as const) {
    let answered = false;
    const {invitations, asked} = around(
      (url, _body, partition) => (partition === 'persist:remote-hub-mine' && !answered ? {status, data: undefined} : good(url)),
      [bench],
    );
    await invitations.follow(link);
    assert.equal(invitations.current()!.error, error);
    assert.equal(invitations.current()!.hub, undefined);
    await invitations.join(1, 'Tom');
    assert.equal(joins(asked), 0);
    answered = true;
    await invitations.retry(1);
    assert.equal(invitations.current()!.hub, 'Rig Bench');
  }
});

test('a saved hub that is joined again keeps its name, and a sign-in that works is never written over', async () => {
  let status = 200;
  const works = around(good, [bench], () => status);
  await works.invitations.follow(link);
  await works.invitations.join(1, 'Tom');
  assert.deepEqual(works.kept, []);
  assert.deepEqual(works.opened, [bench.url]);

  status = 0; // nobody can say: Join asks again
  const unsure = around(good, [bench], () => status);
  await unsure.invitations.follow(link);
  await unsure.invitations.join(1, 'Tom');
  assert.equal(unsure.invitations.current()!.error, 'unreached');
  assert.deepEqual(unsure.kept, []);
  status = 401; // it is over
  await unsure.invitations.join(1, 'Tom');
  assert.deepEqual(unsure.kept, [{url: bench.url, name: 'My bench', partition: 'invitation-1'}]);
});

test('a link that takes the place of an open question says so, one after a question that is over does not', async () => {
  let state = 'open';
  const {invitations} = around(url =>
    url.endsWith('/join/look') ? {status: 200, data: {state, hub: {name: 'Rig Bench'}, by: 'Ada'}} : good(url),
  );
  await invitations.follow(link);
  assert.equal(invitations.current()!.swapped, undefined);
  state = 'used';
  await invitations.follow(link);
  assert.equal(invitations.current()!.swapped, true);
  await invitations.follow(link);
  assert.equal(invitations.current()!.swapped, undefined);
});

test('a plain link of the network says that it is read by others, and this computer and https say nothing', async () => {
  const look = (url: string): Answer =>
    url.endsWith('/join/code')
      ? {status: 200, data: {code: CODE}}
      : {status: 200, data: {state: 'open', for: 'guest', hub: {name: 'Rig Bench'}, by: 'Ada', here: false}};
  for (const [origin, plain] of [
    ['http://furuta.local:30470', true],
    ['http://127.0.0.1:30470', undefined],
    ['https://lab.example.org', undefined],
  ] as const) {
    const {invitations, shown} = around(look);
    await invitations.follow({origin, ticket: TICKET});
    assert.equal(shown.at(-1)?.plain, plain, origin);
    assert.equal(shown[0]?.plain, plain, `${origin} at once`);
  }
});

/** A server with New hub…: what it answers for the making and for the sign-in that follows. */
function maker(made: Answer, joined: Answer = {status: 200, data: {url: '/h/pump-study/'}}) {
  const asked: {partition: string; url: string; body: object; ms?: number}[] = [];
  const kept: {url: string; name: string; partition: string}[] = [];
  const forgot: string[] = [];
  const deps: Parameters<typeof makeHub>[0] = {
    post: async (partition, url, body, ms) => {
      asked.push({partition, url, body, ms});
      return url.endsWith('/auth/hubs') ? made : joined;
    },
    partitionOf: hub => `saved-${hub.id}`,
    keep: async (hub, partition) => {
      kept.push({...hub, partition});
      return {...bench, ...hub, id: 'new'};
    },
    forget: partition => forgot.push(partition),
  };
  return {deps, asked, kept, forgot};
}
const given = {status: 200, data: {id: 'pump-study', name: 'Pump Study', url: '/h/pump-study/', code: CODE}};

test('New hub… on a server is asked through the saved hub, and signs in with the code in a session of its own', async () => {
  const {deps, asked, kept, forgot} = maker(given);
  const made = await makeHub(deps, bench, 'Pump Study');
  assert.ok('hub' in made);
  // the code stays here
  assert.ok(!JSON.stringify(made).includes(CODE));
  assert.deepEqual(
    asked.map(a => [a.url, a.body]),
    [
      ['https://lab.example.org/h/lab/auth/hubs', {name: 'Pump Study'}],
      ['https://lab.example.org/join', {code: CODE, name: ''}],
    ],
  );
  assert.equal(asked[0]!.partition, 'saved-mine');
  assert.ok((asked[0]!.ms ?? 0) >= 60_000, 'the server starts the apps before it answers');
  const own = asked[1]!.partition;
  assert.notEqual(own, 'saved-mine');
  assert.deepEqual(kept, [{url: 'https://lab.example.org/h/pump-study', name: 'Pump Study', partition: own}]);
  assert.deepEqual(forgot, [own]);
});

test('New hub… that is refused says why, as the server does or by its status, and signs in nowhere', async () => {
  const taken = 'There is already something at ~/Hubs/Pump Study on the server. Pick another name.';
  for (const [answer, says] of [
    [{status: 409, data: {error: taken}}, taken],
    [{status: 403, data: null}, 'Only the host of a hub there can make one.'],
    [{status: 404, data: null}, 'That server can’t make hubs. Update Paperboat there.'],
    [{status: 0, data: null}, 'The server can’t be reached.'],
    [{status: 200, data: {}}, 'The server couldn’t make the hub.'],
  ] as const) {
    const {deps, asked, kept} = maker(answer);
    assert.deepEqual(await makeHub(deps, bench, 'Pump Study'), {error: says});
    assert.equal(asked.length, 1);
    assert.equal(kept.length, 0);
  }
});

test('New hub… whose sign-in fails says that the hub is there, and keeps no hub', async () => {
  for (const joined of [
    {status: 409, data: {state: 'used'}},
    {status: 0, data: null},
    // a page on another origin is not taken
    {status: 200, data: {url: '//elsewhere.example.org/h/x/'}},
  ]) {
    const {deps, kept, forgot} = maker(given, joined);
    const made = await makeHub(deps, bench, 'Pump Study');
    assert.ok('error' in made && made.error.startsWith('The hub was made, but'));
    assert.equal(kept.length, 0);
    assert.equal(forgot.length, 1);
  }
});
