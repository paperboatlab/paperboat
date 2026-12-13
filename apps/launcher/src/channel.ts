// What the selected update channel offers (the owner, 2026-12-13; hub note "Launcher self-update"): the one rule the
// top right's Check for updates (Updates.tsx) and every app's card (Apps.tsx) follow, as the CLI's channel.hpp does
// for `update --check`, `app list` and `app update`:
// - release: the newest release;
// - beta: the newest of beta and release;
// - dev: the newest of nightly (main, built each night), beta and release; Paperboat has no nightly and names main's
//   newest commit, newer than any release as main holds the next version;
// each only when it is newer than what is installed, so switching channels never moves anyone back, and a fresh install
// takes the same pick (owner, 2026-12-13, after QA). The version tells them apart, as the CLI does: a - part is a beta
// (or a nightly), none a release; GitHub's pre-release flag doesn't count. Plain TypeScript, tested on its own
// (test/channel.test.ts).

export type Channel = 'release' | 'beta' | 'dev';

/** One channel's newest: a version, or main's commit (Paperboat on dev) with where to see it. */
export interface Candidate {
  version: string;
  commit?: string;
  url?: string;
}

/** What is installed: its version, and for Paperboat the commit it was built from ("" when unknown). */
export interface Installed {
  version: string;
  commit?: string;
}

/** A nightly of main: its version has a `-nightly.` part (`1.1.1-nightly.202612130215.g1a2b3c4`). */
export const isNightly = (version: string) => /-nightly\./.test(version);

// SemVer's order, as the CLI's compare_versions: numbers, then what follows the - (none after any, a nightly just
// below none and above every other), its dot parts numbers numerically and before words. NaN for what isn't a version ("dev", "main 0123456").
function parse(v: string) {
  const m = /^v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?(?:\+.*)?$/.exec(v.trim());
  return m ? {n: [+m[1], +m[2], +m[3]], pre: m[4] ? m[4].split('.') : []} : null;
}
/** Above 0 when `a` is newer than `b`; NaN when either is no version. */
export function compareVersions(a: string, b: string): number {
  const x = parse(a),
    y = parse(b);
  if (!x || !y) return Number.NaN;
  for (let i = 0; i < 3; i++) if (x.n[i] !== y.n[i]) return x.n[i] - y.n[i];
  if (!x.pre.length || !y.pre.length) return (x.pre.length ? 0 : 1) - (y.pre.length ? 0 : 1);
  const nightly = (p: string[]) => p[0] === 'nightly';
  if (nightly(x.pre) !== nightly(y.pre)) return nightly(x.pre) ? 1 : -1; // a nightly of main is above every beta and rc of its version
  const num = (s: string) => /^\d+$/.test(s);
  for (let i = 0; i < Math.max(x.pre.length, y.pre.length); i++) {
    const s = x.pre[i],
      t = y.pre[i];
    if (s === undefined || t === undefined) return s === undefined ? -1 : 1;
    if (num(s) && num(t)) {
      if (s.length !== t.length) return s.length - t.length; // no leading zeros: longer is larger, past 2^53 too
      if (s !== t) return s < t ? -1 : 1;
    } else if (num(s) !== num(t)) return num(s) ? -1 : 1;
    else if (s !== t) return s < t ? -1 : 1;
  }
  return 0;
}

export type Stream = 'release' | 'beta' | 'nightly' | 'commit';
/** Which stream `c` is: main's commit, a nightly, a beta (a - part) or a release. */
export function streamOf(c: Candidate): Stream {
  if (c.commit) return 'commit';
  if (isNightly(c.version)) return 'nightly';
  return /^v?\d+\.\d+\.\d+-/.test(c.version) ? 'beta' : 'release';
}
const TAKES: Record<string, Stream[]> = {release: ['release'], beta: ['release', 'beta'], dev: ['release', 'beta', 'nightly', 'commit']};

/** Whether `channel` takes `c`: release takes releases, beta betas and releases, dev those, nightlies and main. */
export const onChannel = (channel: string, c: Candidate): boolean => (TAKES[channel] ?? []).includes(streamOf(c));

type Newest = Partial<Record<string, string | Candidate | null>> | null | undefined;
const candidates = (newest: Newest): Candidate[] =>
  Object.values(newest ?? {}).flatMap(n => (!n ? [] : [typeof n === 'string' ? {version: n} : n]));

/** The newest of `newest`'s versions (`app list`'s `newest`, `update --check`'s `channels`) that `channel` takes: what
 *  a fresh install takes, and the offer before it is held against what is installed. main's commit beats every
 *  version. Null: none. */
export function pickOf(channel: string, newest: Newest): Candidate | null {
  let best: Candidate | null = null;
  for (const c of candidates(newest)) {
    if (!onChannel(channel, c)) continue;
    if (!best || (!best.commit && (c.commit || compareVersions(c.version, best.version) > 0))) best = c;
  }
  return best;
}

/** What `channel` offers in place of `installed`: its pick (pickOf), when it is newer. main's commit is newer when it
 *  isn't the one installed; from a build whose commit isn't known, only when a version on the channel is newer than
 *  the one installed (main is newer still), so it isn't offered on every check. Null: nothing to update to. */
export function offerOf(channel: string, installed: Installed | null | undefined, newest: Newest): Candidate | null {
  const c = pickOf(channel, newest);
  if (!c || !installed) return c;
  if (c.commit)
    return installed.commit
      ? c.commit === installed.commit
        ? null
        : c
      : candidates(newest).some(x => !x.commit && onChannel(channel, x) && compareVersions(x.version, installed.version) > 0)
        ? c
        : null;
  return compareVersions(c.version, installed.version) > 0 ? c : null;
}

/** A version short enough for a key: a nightly as `nightly 1a2b3c4`, main's commit as `main 1a2b3c4`. */
export function shortVersion(c: Candidate): string {
  if (c.commit) return `main ${c.commit.slice(0, 7)}`;
  const m = /-nightly\.\d+\.g([0-9a-f]+)$/.exec(c.version);
  return m ? `nightly ${m[1]}` : c.version;
}
