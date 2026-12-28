// Opening a station of a shared hub in its Simplicial: what the address takes, for each kind of station the list has.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {mergeScopedStations} from '@paperboat/client/browser';
import {stationQuery} from '../src/stationLink.ts';

test('a hub file opens by its path, the scratchpad by no query, and a package station has no address', () => {
  // as the gateway lists them: of a built-in or a package's station no folder of the server, a made-up path instead
  const stations = mergeScopedStations(
    [
      {name: 'scratchpad', source: 'builtin'},
      {name: 'another', source: 'builtin'},
      {name: 'pendulum', source: 'package', package: 'pendulum'},
    ],
    [{name: 'pump', relPath: 'stations/pump 2.pst', size: 3, modifiedAt: '2026-12-28T00:00:00.000Z'}],
    [],
    {hubActive: true, remote: true},
  );
  assert.deepEqual(
    stations.map(s => [s.name, stationQuery(s)]),
    [
      ['scratchpad', ''],
      ['another', undefined],
      ['pendulum', undefined],
      ['pump', '?open=stations%2Fpump%202.pst'],
    ],
  );
});
