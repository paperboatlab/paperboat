// What the selected update channel offers (the owner, 2026-12-13; hub note "Launcher self-update"): the one rule the
// top right's Check for updates (Updates.tsx) and every app's card (Apps.tsx) follow, as the CLI's channel.hpp does
// for `update --check`, `app list` and `app update`:
// - release: the newest release;
// - beta: the newest beta, never a nightly, though both are GitHub pre-releases;
// - dev: an app's newest nightly (main, built each night); Paperboat has none and names main's newest commit;
// each only when it is newer than what is installed. Plain TypeScript, tested on its own (test/channel.test.ts).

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

// SemVer's order, as the CLI's compare_versions: numbers, then what follows the - (none after any), its dot parts
// numbers numerically and before words. NaN for what isn't a version ("dev", "main 0123456").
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

/** Whether `c` belongs on `channel`: a nightly only on dev, a release (no - part) only on release. */
export function onChannel(channel: string, c: Candidate): boolean {
  if (c.commit) return channel === 'dev';
  const pre = /^v?\d+\.\d+\.\d+-/.test(c.version);
  if (channel === 'release') return !pre && !isNightly(c.version);
  if (channel === 'beta') return pre && !isNightly(c.version);
  if (channel === 'dev') return isNightly(c.version);
  return false;
}

/** What `channel` offers in place of `installed`, from each channel's newest (`app list`'s `newest`, `update
 *  --check`'s `channels`): that channel's, when it is on it and newer; a commit when it isn't the one installed. Null:
 *  nothing to update to. */
export function offerOf(
  channel: string,
  installed: Installed | null | undefined,
  newest: Partial<Record<string, string | Candidate | null>> | null | undefined,
): Candidate | null {
  const n = newest?.[channel];
  if (!n) return null;
  const c = typeof n === 'string' ? {version: n} : n;
  if (!onChannel(channel, c)) return null;
  if (!installed) return c;
  if (c.commit) return c.commit === installed.commit ? null : c;
  return compareVersions(c.version, installed.version) > 0 ? c : null;
}

/** A version short enough for a key: a nightly as `nightly 1a2b3c4`, main's commit as `main 1a2b3c4`. */
export function shortVersion(c: Candidate): string {
  if (c.commit) return `main ${c.commit.slice(0, 7)}`;
  const m = /-nightly\.\d+\.g([0-9a-f]+)$/.exec(c.version);
  return m ? `nightly ${m[1]}` : c.version;
}
