// A release with an archive per machine (pb#415): the journeys take its Linux x86_64 archive only, in fetch.sh
// (against a gh of files) and in setup.ts (linuxArchive), never a Mac's beside it as a second release of the app.
//   node --test --experimental-strip-types archives.test.ts
import assert from 'node:assert/strict';
import {execFileSync, spawnSync} from 'node:child_process';
import {chmodSync, mkdtempSync, readdirSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {after, test} from 'node:test';
import {linuxArchive} from './archives.ts';

const assets: Record<string, string[]> = {
  paperboat: ['paperboat-cli-0.6.0-1.x86_64.rpm', 'paperboat-launcher-0.6.0.x86_64.rpm', 'paperboat-0.6.0.dmg'],
  simplicial: ['simplicial-0.6.1.tar.gz', 'simplicial-0.6.1-darwin-arm64.tar.gz'],
  julix: ['julix-0.5.4-darwin-arm64.tar.gz', 'julix-0.5.4-linux-x86_64.tar.gz', 'julix-0.5.4-linux-arm64.tar.gz'],
  malachite: [
    'malachite-0.8.0-beta.2-app.tar.gz',
    'malachite-0.8.0-beta.2-darwin-x86_64-app.tar.gz',
    'malachite-0.8.0-beta.2-darwin-x86_64.tar.gz',
    'malachite-0.8.0-beta.2.tar.gz',
  ],
  articula: ['articula-0.5.4-darwin-arm64.tar.gz', 'articula-0.5.4.tar.gz', 'articula-0.5.4.tar.gz.sig'],
};

test('linuxArchive: the plain and the linux-x86_64 name, with their version', () => {
  assert.deepEqual(linuxArchive('julix-0.5.4.tar.gz'), {app: 'julix', version: '0.5.4'});
  assert.deepEqual(linuxArchive('julix-0.5.4-linux-x86_64.tar.gz'), {app: 'julix', version: '0.5.4'});
  assert.deepEqual(linuxArchive('malachite-0.8.0-beta.2.tar.gz'), {app: 'malachite', version: '0.8.0-beta.2'});
  assert.deepEqual(linuxArchive('malachite-0.8.0-beta.2-linux-x86_64.tar.gz'), {app: 'malachite', version: '0.8.0-beta.2'});
});

test("linuxArchive: never another machine's archive, nor anything else", () => {
  for (const name of [
    'julix-0.5.4-darwin-arm64.tar.gz',
    'julix-0.5.4-darwin-x86_64.tar.gz',
    'julix-0.5.4-linux-arm64.tar.gz',
    'malachite-0.8.0-beta.2-darwin-arm64.tar.gz',
    'malachite-0.16.0-app.tar.gz',
    'malachite-0.16.0-darwin-arm64-app.tar.gz',
    'articula-0.5.4.tar.gz.sig',
    'paperboat-cli-0.6.0-1.x86_64.rpm',
    'julix-latest.tar.gz',
  ])
    assert.equal(linuxArchive(name), undefined, name);
});

const scratch = mkdtempSync(join(tmpdir(), 'archives-test-'));
after(() => rmSync(scratch, {recursive: true, force: true}));

// fetch.sh into <scratch>/<name>, against a gh of files: each repository's newest release v0, its assets above; download
// makes the files a glob matches. With `fails`, each ask fails that many times first, as GitHub does when it answers 504.
function fetchInto(name: string, fails = 0) {
  const bin = join(scratch, name, 'bin'),
    dist = join(scratch, name, 'dist'),
    asked = join(scratch, name, 'asked');
  execFileSync('mkdir', ['-p', bin, dist, asked]);
  // a Mac archive left by an earlier fetch goes too
  writeFileSync(join(dist, 'julix-0.5.3-darwin-arm64.tar.gz'), '');
  const listing = Object.entries(assets)
    .map(([repo, names]) => `paperboatlab/${repo}) names='${names.join(' ')}' ;;`)
    .join('\n    ');
  writeFileSync(
    join(bin, 'gh'),
    `#!/bin/sh
repo= pat= dir=
for a; do case $prev in -R) repo=$a ;; -p) pat=$a ;; -D) dir=$a ;; esac; prev=$a; done
case $repo in
    ${listing}
    *) echo "gh: no $repo" >&2; exit 1 ;;
esac
count="${asked}/$2-\${repo#*/}"
n=$(cat "$count" 2>/dev/null || echo 0)
[ "$n" -ge ${fails} ] || { echo $((n + 1)) > "$count"; echo "gh: HTTP 504: Gateway Timeout" >&2; exit 1; }
case "$1 $2" in
  "release list") echo v0 ;;
  "release view") for n in $names; do echo "$n"; done ;;
  "release download") found=; for n in $names; do case $n in $pat) : > "$dir/$n"; found=1 ;; esac; done
    [ -n "$found" ] || { echo "gh: no asset matches $pat" >&2; exit 1; } ;;
  *) echo "gh: $*" >&2; exit 1 ;;
esac
`,
  );
  chmodSync(join(bin, 'gh'), 0o755);
  const run = spawnSync('sh', [new URL('fetch.sh', import.meta.url).pathname, dist], {
    env: {...process.env, PATH: `${bin}:${process.env.PATH}`, FETCH_PAUSES: '0 0'}, // three tries, at once
    encoding: 'utf8',
  });
  return {status: run.status, stderr: run.stderr, got: readdirSync(dist).sort()};
}

const fetched = [
  ...Object.values(assets)
    .flat()
    .filter(n => linuxArchive(n)),
  'paperboat-cli-0.6.0-1.x86_64.rpm',
  'paperboat-launcher-0.6.0.x86_64.rpm',
].sort();

test("fetch.sh downloads each app's Linux archive only, the names linuxArchive takes", () => {
  const {status, stderr, got} = fetchInto('healthy');
  assert.equal(status, 0, stderr);
  assert.deepEqual(got, fetched);
  // one release per app, as setup.ts reads them
  assert.deepEqual(
    got
      .flatMap(f => linuxArchive(f) ?? [])
      .map(a => `${a.app}@${a.version}`)
      .sort(),
    ['articula@0.5.4', 'julix@0.5.4', 'malachite@0.8.0-beta.2', 'simplicial@0.6.1'],
  );
});

test('fetch.sh asks GitHub again when an ask fails, and fails itself when it keeps failing (paperboat-examples#60)', () => {
  const twice = fetchInto('twice', 2);
  assert.equal(twice.status, 0, twice.stderr);
  assert.deepEqual(twice.got, fetched);
  const down = fetchInto('down', 3);
  assert.notEqual(down.status, 0);
  assert.match(down.stderr, /gh: HTTP 504/);
  assert.deepEqual(down.got, ['julix-0.5.3-darwin-arm64.tar.gz']); // stopped at its first ask: nothing fetched
});
