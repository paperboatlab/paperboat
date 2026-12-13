// What the selected update channel offers (src/channel.ts), the rule both Check for updates and the app cards follow
// (the owner, 2026-12-13; hub note "Launcher self-update").
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {compareVersions, isNightly, offerOf, onChannel, pickOf, shortVersion, streamOf} from '../src/channel.ts';

// The owner's example in real numbers: Articula installed at release K; newest release J; newest beta K beta; main at
// commit I, last night's nightly.
const K = '0.5.1',
  J = '0.6.0',
  K_beta = '0.5.1-beta.2',
  I = '0.6.1-nightly.202612130215.g1a2b3c4';
// as each stream's newest, and as the CLI's `app list` gives them: each channel's pick
const articula = {release: J, beta: K_beta, dev: I};
const picks = {release: J, beta: J, dev: I};
const at = (version: string) => ({version});

test("the owner's example: dev offers I, beta and release J (beta takes the newest of beta and release)", () => {
  for (const newest of [articula, picks]) {
    assert.equal(offerOf('dev', at(K), newest)?.version, I);
    assert.equal(offerOf('beta', at(K), newest)?.version, J);
    assert.equal(offerOf('release', at(K), newest)?.version, J);
    // a fresh install takes the same pick
    assert.equal(pickOf('release', newest)?.version, J);
    assert.equal(pickOf('beta', newest)?.version, J);
    assert.equal(pickOf('dev', newest)?.version, I);
  }
});

test('a year-old beta: beta and dev take the newest release, to install and to update to', () => {
  const julix = {release: '0.4.1', beta: '0.1.0-beta.18', dev: null};
  assert.equal(pickOf('beta', julix)?.version, '0.4.1');
  assert.equal(pickOf('dev', julix)?.version, '0.4.1');
  assert.equal(offerOf('beta', at('0.1.0-beta.18'), julix)?.version, '0.4.1');
  assert.equal(offerOf('dev', at('0.1.0-beta.18'), julix)?.version, '0.4.1');
  assert.equal(offerOf('beta', at('0.4.1'), julix), null);
});

test('each only when newer than what is installed; nothing installed takes the newest', () => {
  assert.equal(offerOf('release', at(J), articula), null);
  assert.equal(offerOf('beta', at('0.5.0'), {release: '0.5.0', beta: K_beta})?.version, K_beta);
  assert.equal(offerOf('beta', at('0.5.0'), {release: '0.4.0', beta: K_beta})?.version, K_beta);
  assert.equal(offerOf('beta', at(K_beta), {beta: K_beta}), null);
  assert.equal(offerOf('beta', at('0.6.0'), {release: J, beta: '0.7.0-beta.1'})?.version, '0.7.0-beta.1');
  assert.equal(offerOf('dev', at(I), articula), null);
  assert.equal(offerOf('dev', at('0.6.1'), articula), null); // a release past the nightly: nothing older
  assert.equal(offerOf('dev', at(K), {release: J, beta: K_beta, dev: null})?.version, J);
  assert.equal(offerOf('release', null, articula)?.version, J);
  assert.equal(offerOf('release', at(K), {release: null, beta: K_beta}), null);
  assert.equal(offerOf('nightly', at(K), articula), null);
});

test('no channel moves anyone back', () => {
  for (const ch of ['release', 'beta', 'dev']) {
    assert.equal(offerOf(ch, at(I), articula), null); // a nightly installed: nothing older
    assert.equal(offerOf(ch, at('9.0.0'), articula), null);
  }
});

test('a nightly is only on dev; the version tells a beta from a release, as the CLI does', () => {
  assert.ok(isNightly(I));
  assert.ok(!isNightly(K_beta));
  assert.equal(offerOf('beta', at(K), {beta: I}), null);
  assert.ok(!onChannel('beta', {version: I}));
  assert.ok(!onChannel('release', {version: I}));
  assert.ok(onChannel('dev', {version: J}));
  assert.ok(onChannel('dev', {version: K_beta}));
  assert.ok(onChannel('beta', {version: J}));
  assert.ok(!onChannel('release', {version: K_beta}));
  assert.equal(streamOf({version: K_beta}), 'beta');
  assert.equal(streamOf({version: 'v0.6.1-rc1'}), 'beta');
  assert.equal(streamOf({version: '0.6.0+build-1'}), 'release'); // a + part doesn't count, as channel.cpp
  assert.equal(streamOf({version: I}), 'nightly');
});

test("Paperboat on dev: main's newest commit, when it isn't the one this was built from", () => {
  const main = {
    version: 'main 0123456',
    commit: '0123456789abcdef',
    url: 'https://github.com/paperboatlab/paperboat/commit/0123456789abcdef',
  };
  assert.equal(offerOf('dev', {version: '0.8.0-dev', commit: 'ffff'}, {dev: main}), main);
  assert.equal(offerOf('dev', {version: '0.8.0-dev', commit: main.commit}, {dev: main}), null);
  // built where the commit wasn't recorded: only when a release or beta is newer (main is newer still)
  assert.equal(offerOf('dev', {version: '0.8.0-dev', commit: ''}, {dev: main}), null);
  assert.equal(offerOf('dev', {version: '0.8.0-dev', commit: ''}, {release: '0.7.0', dev: main}), null);
  assert.equal(offerOf('dev', {version: '0.7.0', commit: ''}, {release: '0.8.0', dev: main}), main);
  assert.equal(pickOf('dev', {release: '99.0.0', dev: main}), main); // main beats every version
  assert.equal(offerOf('release', {version: '0.8.0-dev'}, {dev: main}), null);
  assert.equal(shortVersion(main), 'main 0123456');
  assert.equal(shortVersion({version: I}), 'nightly 1a2b3c4');
  assert.equal(shortVersion({version: J}), J);
});

test("versions in SemVer's order, as the CLI's: each night above the last, all below the next release", () => {
  assert.ok(compareVersions('0.6.1-nightly.202612130215.g0000000', '0.6.1-nightly.202612120215.gfffffff') > 0);
  assert.ok(compareVersions('0.6.1-nightly.202612130215.g1', '0.6.0') > 0);
  assert.ok(compareVersions('0.6.1-nightly.202612130215.g1', '0.6.1') < 0);
  // a nightly of main is above every beta and rc of its version, as the CLI's
  assert.ok(compareVersions('0.7.0-nightly.202612130215.g1', '0.7.0-beta.9') > 0);
  assert.ok(compareVersions('0.7.0-nightly.202612130215.g1', '0.7.0-rc1') > 0);
  assert.ok(compareVersions('0.7.0-rc1', '0.7.0-nightly.202612130215.g1') < 0);
  assert.ok(compareVersions('0.7.0-nightly.202612130215.g1', '0.7.0') < 0);
  assert.ok(compareVersions('0.7.0-nightly.202612130215.g1', '0.8.0-rc1') < 0);
  assert.ok(compareVersions('0.5.1', '0.5.1-beta.2') > 0);
  assert.ok(compareVersions('0.5.1-beta.10', '0.5.1-beta.2') > 0);
  assert.ok(compareVersions('v1.0.0', '1.0.0') === 0);
  assert.ok(Number.isNaN(compareVersions('main 0123456', '1.0.0')));
});

test('dev follows main: a nightly built after a beta or rc of the next version is offered over it', () => {
  const beta = '0.7.0-beta.1',
    rc = '0.7.0-rc1',
    night = '0.7.0-nightly.202612140215.gabcdef0',
    later = '0.7.0-nightly.202612150215.g1234567';
  assert.deepEqual(offerOf('dev', at('0.6.0'), {release: '0.6.0', beta, nightly: night}), {version: night});
  assert.deepEqual(offerOf('dev', at(beta), {release: '0.6.0', beta, nightly: night}), {version: night});
  assert.equal(offerOf('dev', at(night), {release: '0.6.0', beta, nightly: night}), null);
  assert.deepEqual(offerOf('beta', at('0.6.0'), {release: '0.6.0', beta, nightly: night}), {version: beta}); // beta never takes it
  assert.deepEqual(offerOf('dev', at(night), {release: '0.6.0', beta, rc, nightly: later}), {version: later});
  assert.deepEqual(offerOf('dev', at(rc), {release: '0.6.0', beta, rc, nightly: later}), {version: later});
  assert.deepEqual(offerOf('dev', at(later), {release: '0.7.0', nightly: later}), {version: '0.7.0'}); // 0.7.0 is above its nightlies
  assert.deepEqual(offerOf('dev', at(later), {release: '0.7.0', nightly: '0.7.1-nightly.202612160215.g7654321'}), {
    version: '0.7.1-nightly.202612160215.g7654321',
  });
});
