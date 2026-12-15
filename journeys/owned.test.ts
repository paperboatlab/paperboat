// Self-test of owned.ts: on the user's own folders (the ones a wrong JOURNEYS_ROOT could name) claim() and release()
// refuse, and nothing in them changes; on a folder of its own a run creates, re-claims and releases it.
//   node --test --experimental-strip-types owned.test.ts
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {existsSync, mkdirSync, mkdtempSync, readdirSync, rmSync, writeFileSync} from 'node:fs';
import {homedir, tmpdir} from 'node:os';
import {join} from 'node:path';
import {test} from 'node:test';
import {claim, MARK, ours, release} from './owned.ts';

const home = homedir(),
  uid = process.getuid?.() ?? 0;
const theirs = [
  join(home, '.local/share/paperboat'),
  join(home, '.local/share'),
  join(home, '.config'),
  `/run/user/${uid}`,
  `/run/user/${uid}/paperboat`,
  join(home, 'Projects'),
  home,
  '/',
  '/tmp',
  join(home, '.cache'),
  join(home, '.local'),
  join(home, '.local/share/paperboat/state'),
  join(home, '.local/share/containers'),
  join(home, '.local/share/containers/storage'),
  '/home',
];
/** What is there: the folder's own entries. Another process may add to /tmp (or change an entry) while a test runs, so a
 *  test compares what it is about: that nothing that was there is gone (`kept`), and that no marker was planted. */
const snapshot = (d: string): string[] | 'absent' | 'unreadable' => {
  if (!existsSync(d)) return 'absent';
  try {
    return readdirSync(d).sort();
  } catch {
    return 'unreadable';
  }
};
const kept = (d: string, before: string[] | 'absent' | 'unreadable') => {
  const after = snapshot(d);
  if (typeof before === 'string' || typeof after === 'string') return assert.equal(after, before);
  assert.deepEqual(
    before.filter(n => !after.includes(n)),
    [],
    `${d}: entries that were there are gone`,
  );
};

// ~/Projects stands for any folder of the user's that exists: refused for having no marker (absent on a CI runner)
const byMarkerOnly = new Set([join(home, 'Projects')]);
for (const d of theirs) {
  test(`refuses ${d} and leaves it as it is`, {skip: byMarkerOnly.has(d) && !existsSync(d) && 'not on this machine'}, () => {
    const before = snapshot(d);
    assert.throws(() => claim(d), /refusing/);
    kept(d, before);
    try {
      release(d);
    } catch (e) {
      assert.match(String(e), /refusing/);
    } // a refusal or a no-op, never a deletion
    kept(d, before);
    assert.equal(existsSync(join(d, MARK)), false);
  });
}

test('an existing folder without the marker is refused and kept', () => {
  const parent = mkdtempSync(join(tmpdir(), 'owned-test-'));
  try {
    const d = join(parent, 'someone-elses');
    mkdirSync(d);
    writeFileSync(join(d, 'keep.txt'), 'keep');
    assert.throws(() => claim(d), /isn't a journeys run's/);
    release(d);
    assert.equal(existsSync(join(d, 'keep.txt')), true);
  } finally {
    rmSync(parent, {recursive: true, force: true});
  }
});

test("a run's own folder: made and marked, wiped when claimed again, deleted when released", () => {
  const parent = mkdtempSync(join(tmpdir(), 'owned-test-'));
  try {
    const d = join(parent, 'run');
    claim(d);
    assert.equal(ours(d), true);
    writeFileSync(join(d, 'old.txt'), 'old');
    claim(d);
    assert.equal(existsSync(join(d, 'old.txt')), false);
    assert.equal(ours(d), true);
    release(d);
    assert.equal(existsSync(d), false);
  } finally {
    rmSync(parent, {recursive: true, force: true});
  }
});

// lib.ts, as every run imports it, refuses each of those as JOURNEYS_ROOT before anything runs
for (const d of [
  join(home, '.local/share/paperboat'),
  join(home, '.local/share'),
  join(home, '.config'),
  `/run/user/${uid}`,
  join(home, 'Projects'),
]) {
  test(`a run with JOURNEYS_ROOT=${d} is refused`, {skip: byMarkerOnly.has(d) && !existsSync(d) && 'not on this machine'}, () => {
    const before = snapshot(d);
    const r = spawnSync(process.execPath, ['--experimental-strip-types', '-e', "import('./lib.ts')"], {
      cwd: new URL('.', import.meta.url).pathname,
      env: {...process.env, JOURNEYS_ROOT: d},
      encoding: 'utf8',
    });
    assert.notEqual(r.status, 0);
    assert.match(r.stderr, /refusing/);
    kept(d, before);
    assert.equal(existsSync(join(d, MARK)), false);
  });
}

// With a marker planted, a symlink must not lead a claim or a release into the user's folders. In a sandbox HOME (the
// user's own folders are never written to): a link in a parent, a link as the folder, a link as the marker.
test("symlinks never lead a claim or a release into the user's folders, marker planted or not", () => {
  const sandbox = mkdtempSync(join(tmpdir(), 'owned-home-'));
  try {
    const script = `
      import {mkdirSync, writeFileSync, symlinkSync, readFileSync, existsSync} from 'node:fs';
      import {join} from 'node:path';
      const H = process.env.HOME, SIGN = 'a paperboat-examples journeys run made this folder and may delete it\\n';
      const data = (p) => { mkdirSync(p, {recursive: true}); writeFileSync(join(p, 'precious.txt'), 'keep'); };
      data(join(H, '.local/share/paperboat')); data(join(H, '.local/share/containers/storage')); data(join(H, 'Music'));
      for (const p of ['.local/share/paperboat', '.local/share/containers/storage', 'Music']) writeFileSync(join(H, p, '.paperboat-journeys'), SIGN);
      symlinkSync(join(H, '.local/share'), join(H, 'ls'));
      symlinkSync(join(H, '.local/share/containers'), join(H, 'ctr'));
      symlinkSync(join(H, '.local/share/paperboat'), join(H, 'pb'));
      data(join(H, 'Docs')); mkdirSync(join(H, 'run')); writeFileSync(join(H, 'run', '.paperboat-journeys'), SIGN);
      symlinkSync(join(H, 'run', '.paperboat-journeys'), join(H, 'Docs', '.paperboat-journeys'));  // a link as the marker
      const {claim, release} = await import(process.env.OWNED);
      const out = {};
      for (const [name, p] of [['ls/paperboat', join(H, 'ls/paperboat')], ['ctr/storage', join(H, 'ctr/storage')], ['pb', join(H, 'pb')], ['Docs', join(H, 'Docs')]]) {
        for (const f of [claim, release]) { try { f(p); out[name + ' ' + f.name] = 'accepted'; } catch (e) { out[name + ' ' + f.name] = String(e.message).startsWith('refusing') ? 'refused' : 'error: ' + e.message; } }
      }
      out.intact = ['.local/share/paperboat', '.local/share/containers/storage', 'Docs'].every(p => existsSync(join(H, p, 'precious.txt')));
      console.log(JSON.stringify(out));`;
    const r = spawnSync(process.execPath, ['--experimental-strip-types', '--input-type=module', '-e', script], {
      encoding: 'utf8',
      env: {PATH: process.env.PATH, HOME: sandbox, OWNED: new URL('./owned.ts', import.meta.url).href},
    });
    assert.equal(r.status, 0, r.stderr);
    const out = JSON.parse(r.stdout.trim().split('\n').at(-1)!);
    // every claim refused; a release refused, or a no-op on a folder that isn't a run's (the data below shows which)
    for (const [k, v] of Object.entries(out)) if (k.endsWith(' claim')) assert.equal(v, 'refused', `${k}: ${v}`);
    for (const [k, v] of Object.entries(out)) if (k.endsWith(' release')) assert.ok(v === 'refused' || v === 'accepted', `${k}: ${v}`);
    assert.equal(out.intact, true, "the user's data is gone");
  } finally {
    rmSync(sandbox, {recursive: true, force: true});
  }
});
