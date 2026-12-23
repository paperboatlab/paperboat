// Which addresses the Launcher hands the browser for Release notes, and which rows a card's menu has (src/releasePage.ts;
// paperboat#750).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {PAPERBOAT_REPO, noteRows, releasePage} from '../src/releasePage.ts';

const repo = 'https://github.com/paperboatlab/julix';
const page = (tag: string, of = repo) => `${of}/releases/tag/${tag}`;

test("a release's page on the app's own repository, as https, is its address", () => {
  assert.equal(releasePage(page('v0.9.3'), repo), page('v0.9.3'));
  assert.equal(releasePage(page('nightly'), `${repo}.git`), page('nightly'));
  // apps.toml may write owner/name (github_slug), and GitHub's names are not case-sensitive
  assert.equal(releasePage(page('v0.9.3'), 'paperboatlab/Julix'), page('v0.9.3'));
  assert.equal(
    releasePage(page('v0.13.0', `https://github.com/${PAPERBOAT_REPO}`), PAPERBOAT_REPO),
    page('v0.13.0', `https://github.com/${PAPERBOAT_REPO}`),
  );
});

test('any other address is none', () => {
  for (const url of [
    page('v0.9.3').replace('https:', 'http:'),
    page('v0.9.3', 'https://example.org/paperboatlab/julix'),
    page('v0.9.3', 'https://github.com/paperboatlab/julix-evil'),
    page('v0.9.3', 'https://github.com/someone/julix'),
    page('v0.9.3').replace('//', '//me:secret@'),
    `${repo}/releases/download/v0.9.3/julix.tar.gz`,
    `${repo}/releases/tag/../../../julix-evil`,
    'javascript:alert(1)',
    'file:///etc/passwd',
    'not an address',
    '',
    null,
    undefined,
  ])
    assert.equal(releasePage(url, repo), null, String(url));
  assert.equal(releasePage(page('v0.9.3'), ''), null);
});

const installed = (version: string) => ({
  installed: {version, from: ''},
  source: 'index' as const,
  repo,
  release_pages: {'0.9.3': page('v0.9.3'), '0.10.0': page('v0.10.0'), '0.10.1-nightly.202612220215.g1a2b3c4': page('nightly')},
});

test('a card with an update has the offered version first, then the installed one', () => {
  assert.deepEqual(noteRows(installed('0.9.3'), {version: '0.10.0'}), [
    {label: 'Release notes 0.10.0', url: page('v0.10.0')},
    {label: 'Release notes 0.9.3', url: page('v0.9.3')},
  ]);
});

test('without an update it has the installed one only', () => {
  assert.deepEqual(noteRows(installed('0.9.3'), null), [{label: 'Release notes 0.9.3', url: page('v0.9.3')}]);
});

test("a nightly's row says its commit and opens the nightly's page", () => {
  const nightly = '0.10.1-nightly.202612220215.g1a2b3c4';
  assert.deepEqual(noteRows(installed(nightly), null), [{label: 'Release notes nightly 1a2b3c4', url: page('nightly')}]);
  assert.deepEqual(noteRows(installed('0.10.0'), {version: nightly})[0], {label: 'Release notes nightly 1a2b3c4', url: page('nightly')});
});

test('no rows from a folder, a file or a checkout, not installed, or for a version with no release known', () => {
  for (const source of ['folder', 'file', 'checkout'] as const)
    assert.deepEqual(noteRows({...installed('0.9.3'), source}, {version: '0.10.0'}), []);
  assert.deepEqual(noteRows({...installed('0.9.3'), installed: null}, null), []);
  assert.deepEqual(noteRows({...installed('0.9.3'), repo: ''}, null), []);
  assert.deepEqual(noteRows(installed('0.8.0'), null), []);
  assert.deepEqual(noteRows({...installed('0.9.3'), release_pages: undefined}, null), []);
});
