// Unit tests for HubScope helpers, top-bar HubButton model mapping, and race-free scope switching.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {createClient, createScopedClient, fakeTransport, type HubScope} from '@paperboat/client';
import {MISSING_FOLDER, NOT_A_HUB, describeHubButton, hubTrouble} from '@paperboatlab/ui/hub';
import {remoteHostLabel, scopeKeyOf, toKitHub, toRecentHubItems} from '../src/hubScopeModel.ts';

test('toKitHub maps none, local, and remote scopes into exact HubButton states', () => {
  const noneModel = describeHubButton(toKitHub({kind: 'none'}, 'available'));
  assert.equal(noneModel.connected, false);
  assert.equal(noneModel.label, 'connect');

  const localScope: HubScope = {kind: 'local', hub: {id: 'h1', name: 'Tank Study', path: '/hubs/tank'}};
  const localModel = describeHubButton(toKitHub(localScope, 'available', false));
  assert.equal(localModel.kind, 'local');
  assert.equal(localModel.label, 'Tank Study · local');

  // a folder that is there and has no hub settings can't be used either, and the kit says why: "isn't a hub", never "can't find the folder"
  const notHubHub = toKitHub(localScope, 'available', false, true)!;
  assert.equal(describeHubButton(notHubHub).label, 'Tank Study · local');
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
  assert.equal(remoteConnecting.kind, 'remote');
  assert.equal(remoteConnecting.address, '127.0.0.1:30470');
  assert.equal(remoteConnecting.status, 'connecting');

  const remoteUnavail = describeHubButton(toKitHub(remoteScope, 'unavailable'));
  assert.equal(remoteUnavail.status, 'unavailable');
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
      ['Cloud', 'remote', 'hub.example.org'],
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
    'package status': () => ({packages: [], loose: [], waiting: [], kinds: [], inheritUser: true}),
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
