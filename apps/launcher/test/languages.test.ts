// Languages by the names people know, from the runtimes' manifests (src/languages.ts): a runtime no code knows is shown
// as well as Julia is (paperboat#164).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import type {Runtime} from '@paperboat/client/browser';
import {stationLanguage} from '../src/languages.ts';
import {needs, runsAs} from '../src/runsAs.ts';

const runtime = (name: string, label?: string): Runtime => ({
  name,
  ...(label ? {label} : {}),
  version: '9.2',
  modes: ['station'],
  backends: {native: {usable: true, ready: true, version: '9.2.0'}},
});

test("a station's language is its runtime's label, and one with no runtime has a name of its own", () => {
  const list = [runtime('julia', 'Julia'), runtime('octave', 'GNU Octave'), runtime('plain')];
  assert.deepEqual(stationLanguage('julia', list), {mark: 'jl', name: 'Julia'});
  assert.deepEqual(stationLanguage('octave', list), {mark: 'oc', name: 'GNU Octave'});
  assert.deepEqual(stationLanguage('cpp', list), {mark: 'c++', name: 'C++'});
  assert.deepEqual(stationLanguage('pst', list), {mark: 'pst', name: 'Simplicial .pst'});
  assert.equal(stationLanguage('plain', list).name, 'plain'); // its manifest gives no label
  assert.equal(stationLanguage('julia').name, 'julia'); // the runtimes haven't come yet
});

test("what runs a runtime on this computer is its label's", () => {
  assert.equal(runsAs(runtime('octave', 'GNU Octave')), "uses this computer's GNU Octave 9.2");
  assert.equal(needs(runtime('octave', 'GNU Octave')), 'Needs Podman or Docker, or GNU Octave on this computer');
});
