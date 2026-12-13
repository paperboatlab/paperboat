// What the selected update channel offers (src/channel.ts), the rule both Check for updates and the app cards follow
// (the owner, 2026-12-13; hub note "Launcher self-update").
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {compareVersions, isNightly, offerOf, onChannel, shortVersion} from '../src/channel.ts';

// The owner's example in real numbers: Articula installed at release K; newest release J; newest beta K beta; main at
// commit I, last night's nightly.
const K = '0.5.1',
  J = '0.6.0',
  K_beta = '0.5.1-beta.2',
  I = '0.6.1-nightly.202612130215.g1a2b3c4';
const articula = {release: J, beta: K_beta, dev: I};
const at = (version: string) => ({version});

test("the owner's example: dev offers I, beta nothing (K is newer than K beta), release J", () => {
  assert.equal(offerOf('dev', at(K), articula)?.version, I);
  assert.equal(offerOf('beta', at(K), articula), null);
  assert.equal(offerOf('release', at(K), articula)?.version, J);
});

test('each only when newer than what is installed; nothing installed takes the newest', () => {
  assert.equal(offerOf('release', at(J), articula), null);
  assert.equal(offerOf('beta', at('0.5.0'), articula)?.version, K_beta);
  assert.equal(offerOf('beta', at(K_beta), articula), null);
  assert.equal(offerOf('dev', at(I), articula), null);
  assert.equal(offerOf('dev', at('0.6.1'), articula), null); // a release past the nightly: nothing older
  assert.equal(offerOf('release', null, articula)?.version, J);
  assert.equal(offerOf('release', at(K), {release: null, beta: K_beta}), null);
  assert.equal(offerOf('nightly', at(K), articula), null);
});

test('a nightly is never a beta, a release never a nightly', () => {
  assert.ok(isNightly(I));
  assert.ok(!isNightly(K_beta));
  assert.equal(offerOf('beta', at(K), {beta: I}), null);
  assert.ok(!onChannel('beta', {version: I}));
  assert.ok(!onChannel('release', {version: I}));
  assert.ok(!onChannel('dev', {version: J}));
  assert.ok(!onChannel('release', {version: K_beta}));
  assert.ok(!onChannel('beta', {version: J})); // as the CLI's channel.cpp: a beta has a - part
});

test("Paperboat on dev: main's newest commit, when it isn't the one this was built from", () => {
  const main = {
    version: 'main 0123456',
    commit: '0123456789abcdef',
    url: 'https://github.com/paperboatlab/paperboat/commit/0123456789abcdef',
  };
  assert.equal(offerOf('dev', {version: '0.8.0-dev', commit: 'ffff'}, {dev: main}), main);
  assert.equal(offerOf('dev', {version: '0.8.0-dev', commit: main.commit}, {dev: main}), null);
  assert.equal(offerOf('dev', {version: '0.8.0-dev', commit: ''}, {dev: main}), main); // built where Git wasn't
  assert.equal(offerOf('release', {version: '0.8.0-dev'}, {dev: main}), null);
  assert.equal(shortVersion(main), 'main 0123456');
  assert.equal(shortVersion({version: I}), 'nightly 1a2b3c4');
  assert.equal(shortVersion({version: J}), J);
});

test("versions in SemVer's order, as the CLI's: each night above the last, all below the next release", () => {
  assert.ok(compareVersions('0.6.1-nightly.202612130215.g0000000', '0.6.1-nightly.202612120215.gfffffff') > 0);
  assert.ok(compareVersions('0.6.1-nightly.202612130215.g1', '0.6.0') > 0);
  assert.ok(compareVersions('0.6.1-nightly.202612130215.g1', '0.6.1') < 0);
  assert.ok(compareVersions('0.5.1', '0.5.1-beta.2') > 0);
  assert.ok(compareVersions('0.5.1-beta.10', '0.5.1-beta.2') > 0);
  assert.ok(compareVersions('v1.0.0', '1.0.0') === 0);
  assert.ok(Number.isNaN(compareVersions('main 0123456', '1.0.0')));
});
