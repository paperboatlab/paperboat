// What the Apps page's channel and version button writes and says (src/versionState.ts).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {versionText, versionView, type Looked} from '../src/versionState.ts';
import type {Check} from '../src/update.ts';

const NOW = Date.UTC(2026, 11, 23, 12);
const about = (paperboat: string, channel: string, daemon?: string) => ({paperboat, channel, daemon: daemon ? {version: daemon} : null});
/** `update --check`'s answer: `newest` on the channel, a release or main's commit. */
const answer = (channel: string, current: string, newest: string | {version: string; commit: string}, commit = ''): Check => {
  const c = typeof newest === 'string' ? {version: newest, url: ''} : {...newest, url: ''};
  return {channel, current, commit, newest: c, channels: {[channel]: c}, update: true};
};
const looked = (check: Check | null, more: Partial<Looked> = {}): Looked => ({
  asked: 0,
  failed: '',
  seen: check && {at: NOW - 2 * 3600_000, check},
  fresh: true,
  ...more,
});
const view = (a: ReturnType<typeof about>, l: Looked, launcher = a.paperboat) => versionView({launcher, about: a, looked: l, now: NOW});

test('the channel stands once: a version of the channel shown leaves its word out', () => {
  assert.equal(versionText('0.12.1', 'release'), '0.12.1');
  assert.equal(versionText('0.13.0-beta.2', 'beta'), '0.13.0-2');
  assert.equal(versionText('0.12.1', 'beta'), '0.12.1');
  assert.equal(versionText('0.13.0-dev', 'dev'), '0.13.0');
  // of another channel than the one chosen: the full name, as the word beside it would be wrong about it
  assert.equal(versionText('0.13.0-dev', 'beta'), '0.13.0-dev');
  assert.equal(versionText('0.13.0-beta.2', 'release'), '0.13.0-beta.2');
  assert.equal(versionText('0.13.0-beta.2', 'dev'), '0.13.0-beta.2');
});

test('up to date: the hint says the latest and yours', () => {
  const v = view(about('0.12.1', 'release'), looked(answer('release', '0.12.1', '0.12.1')));
  assert.deepEqual(
    [v.tone, v.icon, v.text, v.hint, v.label],
    [
      'plain',
      'refresh',
      '0.12.1',
      'Latest on release: 0.12.1\nYou have the latest version',
      'Version 0.12.1, the latest. Check for updates',
    ],
  );
});

test('outdated: yellow, and the hint and the name say so in words', () => {
  const v = view(about('0.13.0-beta.2', 'beta'), looked(answer('beta', '0.13.0-beta.2', '0.13.0-beta.3')));
  assert.equal(v.tone, 'outdated');
  assert.equal(v.text, '0.13.0-2');
  assert.equal(v.hint, 'Latest on beta: 0.13.0-3\nYou have 0.13.0-2');
  assert.equal(v.label, 'Version 0.13.0-2 is outdated, 0.13.0-3 is out. Check for updates');
});

test("a dev build's hint names its commit", () => {
  const main = {version: 'main 1a2b3c4', commit: '1a2b3c4d5e6f'};
  const v = view(about('0.13.0-dev', 'dev'), looked(answer('dev', '0.13.0-dev', main, '9f8e7d6c5b4a')));
  assert.equal(v.text, '0.13.0');
  assert.equal(v.hint, 'Latest on dev: main 1a2b3c4\nYou have 0.13.0, commit 9f8e7d6');
  const same = view(about('0.13.0-dev', 'dev'), looked(answer('dev', '0.13.0-dev', main, main.commit)));
  assert.equal(same.hint, 'Latest on dev: main 1a2b3c4\nYou have the latest version');
});

test('installed of another channel than the chosen one: its full name', () => {
  const v = view(about('0.13.0-dev', 'beta'), looked(answer('beta', '0.13.0-dev', '0.13.0-beta.3', 'abc1234def')));
  assert.equal(v.text, '0.13.0-dev');
  assert.equal(v.hint, 'Latest on beta: 0.13.0-3\nYou have 0.13.0-dev, commit abc1234');
});

test('not checked yet, and an answer for another channel or from an earlier run says nothing', () => {
  const none = view(about('0.12.1', 'release'), looked(null));
  assert.deepEqual(
    [none.tone, none.hint, none.label],
    ['plain', 'Latest on release: not checked yet', 'Version 0.12.1. Check for updates'],
  );
  assert.equal(view(about('0.12.1', 'beta'), looked(answer('release', '0.12.1', '0.13.0'))).tone, 'plain');
  assert.equal(view(about('0.12.1', 'release'), looked(answer('release', '0.12.1', '0.13.0'), {fresh: false})).tone, 'plain');
  const early = versionView({launcher: '0.12.1', about: null, looked: looked(null), now: NOW});
  assert.deepEqual([early.text, early.hint], ['0.12.1', 'Latest version: not checked yet']);
});

test('could not check: says why and what was last seen, and a known update stays yellow', () => {
  const why = 'GitHub out of reach, retrying at 14:20';
  const never = view(about('0.12.1', 'release'), looked(null, {failed: why}));
  assert.deepEqual([never.tone, never.icon, never.hint], ['plain', 'warning', `Could not check for updates\n${why}`]);
  assert.equal(never.label, 'Version 0.12.1, could not check for updates. Check again');
  // kept from an earlier run: what was last seen
  const kept = view(about('0.12.1', 'release'), looked(answer('release', '0.12.1', '0.12.1'), {failed: why, fresh: false}));
  assert.equal(kept.hint, `Could not check for updates\n${why}\nLast seen on release: 0.12.1, 2 h ago`);
  const old = view(about('0.12.1', 'release'), looked(answer('release', '0.12.1', '0.13.0'), {failed: why}));
  assert.deepEqual([old.tone, old.icon], ['outdated', 'warning']);
  assert.equal(old.hint, `Could not check for updates\n${why}\nLast seen on release: 0.13.0, 2 h ago`);
  assert.equal(old.label, 'Version 0.12.1 is outdated, 0.13.0 is out. Could not check again. Check for updates');
  // a check that fails right after one that answered
  const just = looked(null, {failed: why, seen: {at: NOW, check: answer('release', '0.12.1', '0.12.1')}});
  assert.equal(view(about('0.12.1', 'release'), just).hint, `Could not check for updates\n${why}\nLast seen on release: 0.12.1, just now`);
});

test('an installed update that waits for a restart: what runs, and "restart"', () => {
  const v = view(about('0.13.0', 'release', '0.12.1'), looked(answer('release', '0.12.1', '0.13.0')), '0.12.1');
  assert.deepEqual([v.tone, v.icon, v.word, v.text], ['restart', 'debug-restart', 'restart', '0.12.1']);
  assert.equal(v.hint, '0.13.0 is installed\nRestart to use it');
  assert.equal(v.label, 'Version 0.12.1 runs, 0.13.0 is installed. Restart to use it');
  // the Launcher restarted, paperboatd still runs the version before
  const daemon = view(about('0.13.0', 'release', '0.12.1'), looked(null), '0.13.0');
  assert.equal(daemon.text, '0.13.0');
  assert.equal(daemon.hint, '0.13.0 is installed\nRestart paperboatd to use it');
  assert.equal(daemon.label, 'paperboatd 0.12.1 runs, 0.13.0 is installed. Restart to use it');
  // a newer one than what is installed is out: that is what the check would offer
  assert.equal(view(about('0.13.0', 'release'), looked(answer('release', '0.13.0', '0.13.1')), '0.12.1').tone, 'outdated');
});

test('checking: the icon turns and the text stays', () => {
  const v = view(about('0.12.1', 'release'), looked(answer('release', '0.12.1', '0.13.0'), {asked: 1}));
  assert.deepEqual([v.checking, v.tone, v.text, v.hint], [true, 'plain', '0.12.1', 'Checking for updates']);
  assert.equal(v.label, 'Version 0.12.1, checking for updates');
});
