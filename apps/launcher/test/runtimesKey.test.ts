// The bar's runtimes key (src/runtimesKey.ts): a row for each instance paperboatd holds.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import type {Lease, Runtime} from '@paperboat/client/browser';
import {runtimeRows} from '../src/runtimesKey.ts';

const julia: Runtime = {name: 'julia', version: '1.11.6', modes: ['session'], backends: {}};
const lease = (o: Partial<Lease>): Lease => ({
  id: 'l1',
  runtime: 'julia@1.11',
  mode: 'session',
  owner: 'julix:abc',
  backend: 'podman',
  state: 'running',
  error: '',
  project: '/hub',
  uptime_s: 120,
  idle_s: 0,
  ...o,
});
const label = (app: string) => (app === 'julix' ? 'Julix' : app);

test('a row names the runtime, what it is and who uses it; only a kernel is interrupted', () => {
  const asked: string[] = [];
  const [kernel, station] = runtimeRows(
    [lease({}), lease({id: 'l2', mode: 'station', state: 'idle', idle_s: 60, backend: 'native', owner: 'simplicial'})],
    [julia],
    label,
    id => asked.push(id),
  );
  assert.equal(kernel!.name, 'julia 1.11.6');
  assert.equal(kernel!.state, 'busy');
  assert.equal(kernel!.kind, 'session');
  assert.equal(kernel!.via, 'podman');
  assert.equal(kernel!.note, 'Julix');
  kernel!.onInterrupt!();
  assert.deepEqual(asked, ['l1']);
  assert.equal(station!.state, 'idle');
  assert.equal(station!.kind, 'station');
  assert.equal(station!.via, 'no sandbox');
  assert.equal(station!.idle, 60);
  assert.equal(station!.onInterrupt, undefined);
});

test('one that ended has no row; one that starts says so; on a remote hub nothing is interrupted', () => {
  const rows = runtimeRows([lease({state: 'exited'}), lease({id: 'l3', state: 'building'})], [], label);
  assert.deepEqual(
    rows.map(r => [r.id, r.name, r.state, r.onInterrupt]),
    [['l3', 'julia 1.11', 'starting', undefined]],
  );
});
