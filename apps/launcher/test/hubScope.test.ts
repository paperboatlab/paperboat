// Unit tests for HubScope helpers, top-bar HubButton model mapping, and race-free scope switching.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createClient, createScopedClient, fakeTransport, type HubScope} from '@paperboat/client';
import {MISSING_FOLDER, NOT_A_HUB, describeHubButton, hubTrouble} from '@paperboatlab/ui/hub';
import {
  failureSays,
  remoteHostLabel,
  remotePill,
  remoteSays,
  remoteTrouble,
  scopeKeyOf,
  signInSays,
  toKitHub,
  toRecentHubItems,
} from '../src/hubScopeModel.ts';

test('toKitHub maps none, local, and remote scopes into exact HubButton states', () => {
  const noneModel = describeHubButton(toKitHub({kind: 'none'}, 'available'));
  assert.equal(noneModel.connected, false);
  assert.equal(noneModel.kind, 'disconnected');

  const localScope: HubScope = {kind: 'local', hub: {id: 'h1', name: 'Tank Study', path: '/hubs/tank'}};
  const localModel = describeHubButton(toKitHub(localScope, 'available', false));
  assert.equal(localModel.kind, 'local');
  assert.equal(localModel.name, 'Tank Study');
  assert.equal(localModel.placeLabel, 'local');

  // a folder that is there and has no hub settings can't be used either, and the kit says why: "isn't a hub", never "can't find the folder"
  const notHubHub = toKitHub(localScope, 'available', false, true)!;
  assert.equal(describeHubButton(notHubHub).name, 'Tank Study');
  assert.equal(describeHubButton(notHubHub).missing, true);
  assert.equal(hubTrouble(notHubHub), NOT_A_HUB);
  const goneHub = toKitHub(localScope, 'available', true)!;
  assert.equal(describeHubButton(goneHub).missing, true);
  assert.equal(hubTrouble(goneHub), MISSING_FOLDER);

  const remoteScope: HubScope = {
    kind: 'remote',
    hub: {id: 'r1', url: 'http://127.0.0.1:30470/h/lab', hubId: 'lab', name: 'Shared Lab', lastConnectedAt: ''},
  };
  const remoteConnecting = describeHubButton(toKitHub(remoteScope, 'connecting'));
  assert.equal(remoteConnecting.kind, 'server');
  assert.equal(remoteConnecting.address, '127.0.0.1:30470');
  assert.equal(remoteConnecting.status, 'connecting');

  const remoteUnavail = describeHubButton(toKitHub(remoteScope, 'unavailable'));
  assert.equal(remoteUnavail.status, 'unavailable');
});

const lab: HubScope = {
  kind: 'remote',
  hub: {id: 'r1', url: 'http://127.0.0.1:30470/h/lab', hubId: 'lab', name: 'Shared Lab', lastConnectedAt: ''},
};
// the client's own check and page request against a server that answers so: the words come from what it really says
async function asks(answer: () => Promise<Response>) {
  const client = createScopedClient({local: fakeTransport({}), scope: lab, remoteFetch: answer});
  const status = await client.checkHealth();
  const failed = await client.listStations().then(
    () => assert.fail('the request went through'),
    (e: Error) => e.message,
  );
  return {status, failed};
}

test("a remote hub that can't be reached says why in words, the code apart", async () => {
  for (const [code, words] of [
    ['net::ERR_CONNECTION_REFUSED', "Can't reach this hub. Is it shared, and are you on its network?"],
    ['net::ERR_CONNECTION_TIMED_OUT', "Can't reach this hub. Is it shared, and are you on its network?"],
    ['net::ERR_INTERNET_DISCONNECTED', 'This computer is offline. Connect it to a network, then try again.'],
    ['net::ERR_NAME_NOT_RESOLVED', "Can't find this hub's address. Check how it is spelled, and your network."],
    ['net::ERR_CERT_AUTHORITY_INVALID', "This hub's certificate can't be trusted. Ask whoever shares it."],
  ] as const) {
    const {status, failed} = await asks(() => Promise.reject(new TypeError(code)));
    assert.deepEqual(remoteTrouble(status), {words, signIn: false, code});
    assert.deepEqual(remoteSays(failed), {words, code});
    assert.deepEqual(remotePill(status), {state: 'failed', label: 'unavailable'});
  }
});

test('a server that answers with an error has its own words, and one that does not share the hub the general ones', async () => {
  const server = "The hub's server answered with an error. Try again, or ask whoever shares it.";
  const general = "Can't reach this hub. Is it shared, and are you on its network?";
  for (const [status, words] of [
    [500, server],
    [400, server],
    [502, server],
    [403, general],
    [404, general],
  ] as const) {
    const got = await asks(async () => new Response('', {status}));
    assert.deepEqual(remoteTrouble(got.status), {words, signIn: false, code: `HTTP ${status}`});
    assert.deepEqual(remoteSays(got.failed), {words, code: `HTTP ${status}`});
  }
  // a page that isn't the launcher's answer is the server's error too; words the server sent itself, and a local failure, stay
  assert.equal(remoteSays(`Unexpected token '<', "<!DOCTYPE "... is not valid JSON`).words, server);
  assert.deepEqual(remoteSays('command is not allowed on a remote hub'), {words: 'command is not allowed on a remote hub'});
  assert.equal(remoteTrouble({connectivity: 'connecting', authRequired: false}), null);
  assert.equal(remoteTrouble({connectivity: 'available', authRequired: false}), null);
});

test('a remote hub that only asks for a sign-in is there: a neutral "sign in" pill, in the top bar too', async () => {
  const {status, failed} = await asks(async () => new Response('', {status: 401}));
  const words = 'Sign in with your developer code to see this hub.';
  assert.deepEqual(remoteTrouble(status), {words, signIn: true});
  assert.deepEqual(remoteSays(failed), {words});
  assert.deepEqual(remotePill(status), {state: 'idle', label: 'sign in'});
  const top = describeHubButton(toKitHub(lab, status.connectivity, false, false, status.authRequired));
  assert.equal(top.status, 'sign in');
  assert.equal(top.title, 'Shared Lab · 127.0.0.1:30470 · sign in');
  // while it is being asked again it is connecting, like any other
  assert.equal(describeHubButton(toKitHub(lab, 'connecting', false, false, true)).status, 'connecting');
});

test("this computer's own failure keeps its own words: no hub's server is blamed for it", () => {
  const said = `Unexpected token 'e', "error: no"... is not valid JSON`;
  assert.deepEqual(failureSays(said, false), {words: said});
  assert.equal(failureSays(said, true).words, "The hub's server answered with an error. Try again, or ask whoever shares it.");
  assert.deepEqual(failureSays('remote hub error (500)', true), remoteSays('remote hub error (500)'));
});

test('a refused developer code is said in words, without its number', () => {
  assert.equal(signInSays(401), "That code isn't right. Check it and try again.");
  assert.equal(signInSays(429), 'Too many tries. Wait a moment, then try again.');
  for (const status of [401, 403, 429, 500, 502]) assert.doesNotMatch(signInSays(status), /\d/);
});

test('toRecentHubItems keeps recent hub entries distinct from apps', () => {
  const items = toRecentHubItems([
    {kind: 'local', id: 'h1', name: 'Pump', path: '/hubs/pump', lastConnectedAt: '2026-12-20T10:00:00Z'},
    {kind: 'remote', id: 'r1', name: 'Cloud', url: 'https://hub.example.org/h/c1', hubId: 'c1', lastConnectedAt: '2026-12-20T11:00:00Z'},
  ]);
  assert.equal(items.length, 2);
  assert.deepEqual(
    items.map(i => [i.name, i.place, i.address]),
    [
      ['Pump', 'local', undefined],
      ['Cloud', 'server', 'hub.example.org'],
    ],
  );
  assert.equal(remoteHostLabel('https://hub.example.org/h/c1'), 'hub.example.org');
});

test('scopeKeyOf changes cleanly on every hub switch and fresh scoped clients isolate state and AbortSignals', async () => {
  const local = fakeTransport({
    help: [],
    'app list': [{name: 'malachite', label: 'Malachite', description: '', installed: null, sessions: 0, runtimes: [], repo: ''}],
    'session list': [
      {id: 's-a', app: 'malachite', project: '/hubs/a', port: 1, pid: 1, url: 'http://127.0.0.1:1', log: '', started: 1},
      {id: 's-b', app: 'malachite', project: '/hubs/b', port: 2, pid: 2, url: 'http://127.0.0.1:2', log: '', started: 1},
    ],
    'package status': () => ({packages: [], loose: [], waiting: [], kinds: []}),
    'runtime list': {runtimes: [], errors: [], backends: []},
    'runtime ps': [
      {
        id: 'l-a',
        runtime: 'julia@1.11',
        mode: 'session',
        owner: 'julix',
        backend: 'native',
        state: 'running',
        error: '',
        project: '/hubs/a',
        uptime_s: 1,
        idle_s: 0,
      },
      {
        id: 'l-b',
        runtime: 'julia@1.11',
        mode: 'session',
        owner: 'julix',
        backend: 'native',
        state: 'running',
        error: '',
        project: '/hubs/b',
        uptime_s: 1,
        idle_s: 0,
      },
    ],
  });

  const scopeA: HubScope = {kind: 'local', hub: {id: 'a', name: 'Hub A', path: '/hubs/a'}};
  const scopeB: HubScope = {kind: 'local', hub: {id: 'b', name: 'Hub B', path: '/hubs/b'}};
  const remoteScope: HubScope = {
    kind: 'remote',
    hub: {id: 'r1', url: 'https://lab.example.org/h/r1', hubId: 'r1', name: 'Remote R1', lastConnectedAt: ''},
  };
  assert.notEqual(scopeKeyOf(scopeA), scopeKeyOf(scopeB));
  assert.notEqual(scopeKeyOf(scopeB), scopeKeyOf(remoteScope));

  const scA = createScopedClient({local, scope: scopeA});
  const cA = createClient(scA.transport);
  await cA.refresh({runtimes: true, packages: true});
  assert.deepEqual(
    cA.getState().sessions.map(s => s.id),
    ['s-a'],
  );
  assert.deepEqual(
    cA.getState().instances.map(l => l.id),
    ['l-a'],
  );

  // Switching to remote offline never shows Hub A's sessions or local machine data.
  const scRemote = createScopedClient({
    local,
    scope: remoteScope,
    remoteFetch: async () => {
      throw new Error('network down');
    },
  });
  const cRemote = createClient(scRemote.transport);
  await cRemote.refresh({runtimes: true, packages: true});
  assert.equal(cRemote.getState().sessions.length, 0);
  assert.equal(cRemote.getState().apps.length, 0);
  assert.equal(scRemote.getStatus().connectivity, 'unavailable');
});

test("a remote hub's list is the share's, for its guests, never this computer's", async () => {
  const asked: string[] = [];
  const local = fakeTransport({list: [{id: 'app:own'}]});
  const {transport} = createScopedClient({
    local,
    scope: lab,
    remoteFetch: async url => (asked.push(url), Response.json({rows: [{id: 'app:malachite'}]})),
  });
  assert.deepEqual(await transport.call(['list']), [{id: 'app:malachite'}]);
  assert.deepEqual(asked, ['http://127.0.0.1:30470/h/lab/api/launcher/list']);
  assert.deepEqual(local.calls, []);
});
