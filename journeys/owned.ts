// The folders a run may wipe: only ones a run created itself. claim() makes a folder (it must not exist yet, or be a
// run's own from before: it holds the marker a run writes as it creates it) and marks it; release() deletes a folder
// only while it holds that marker. Neither touches a folder that is, contains or sits inside the user's own (their
// home, their Paperboat, their containers, the XDG folders). owned.test.ts tries them on those folders.
import {existsSync, lstatSync, mkdirSync, readFileSync, realpathSync, rmSync, writeFileSync} from 'node:fs';
import {homedir} from 'node:os';
import {basename, dirname, join, resolve, sep} from 'node:path';

export const MARK = '.paperboat-journeys';
// the words the journeys wrote when they lived in paperboat-examples: a run's folders from before stay its own
const SIGN = 'a paperboat-examples journeys run made this folder and may delete it\n';

const uid = process.getuid?.() ?? 0;
const home = homedir();
/** Folders a run's folder must never be (it would wipe them). */
const never = () => [
  home, '/', '/tmp', '/var', '/run', `/run/user/${uid}`, process.env.XDG_RUNTIME_DIR,
  join(home, '.local'), join(home, '.local/share'), join(home, '.local/state'), join(home, '.config'), join(home, '.cache'),
  process.env.XDG_DATA_HOME, process.env.XDG_CONFIG_HOME, process.env.XDG_CACHE_HOME, process.env.XDG_STATE_HOME,
].filter(Boolean).map(p => resolve(p as string));
/** The user's own trees a run's folder must neither be inside nor contain. */
const theirs = () => [
  join(process.env.XDG_DATA_HOME || join(home, '.local/share'), 'paperboat'), join(home, '.local/share/paperboat'),
  `/run/user/${uid}/paperboat`, `/tmp/paperboat-${uid}`, process.env.XDG_RUNTIME_DIR && join(process.env.XDG_RUNTIME_DIR, 'paperboat'),
  join(home, '.local/share/containers'), join(home, '.config/containers'), `/run/user/${uid}/libpod`, `/run/user/${uid}/containers`,
  join(home, '.config/paperboat'),
].filter(Boolean).map(p => resolve(p as string));

const inside = (a: string, b: string) => a === b || a.startsWith(b.endsWith(sep) ? b : b + sep);

/** Where `p` really is: symlinks resolved along the part of it that exists (a link in a parent can't hide where a
 *  folder lands), the rest as written. */
export function real(p: string): string {
  const d = resolve(p);
  try { return realpathSync(d); } catch {
    const up = dirname(d);
    return up === d ? d : join(real(up), basename(d));
  }
}
/** Each path as written and where it really is (a user's ~/.local/share may itself be a link). */
const both = (ps: string[]) => [...new Set(ps.flatMap(p => [p, real(p)]))];
const isLink = (p: string) => { try { return lstatSync(p).isSymbolicLink(); } catch { return false; } };

/** Throws unless `dir` may be a run's own folder. */
export function check(dir: string, what = 'folder') {
  const d = resolve(dir);
  if (isLink(d)) throw new Error(`refusing: the run's ${what} ${d} is a symlink`);
  const mine = both(never()), them = both(theirs()), homes = both([home]);
  for (const p of new Set([d, real(d)])) {  // as written, and where it really is
    if (mine.includes(p)) throw new Error(`refusing: the run's ${what} ${p} is one of your own folders`);
    if (homes.some(h => inside(h, p))) throw new Error(`refusing: the run's ${what} ${p} contains your home`);
    for (const t of them)
      if (inside(p, t) || inside(t, p)) throw new Error(`refusing: the run's ${what} ${p} is in or holds your ${t}`);
  }
  return d;
}

/** The folder holds a run's marker: a regular file (not a link to one), the user's own, saying what a run writes. */
export const ours = (dir: string) => {
  try {
    if (isLink(dir)) return false;
    const m = join(dir, MARK), st = lstatSync(m);
    return st.isFile() && st.uid === uid && readFileSync(m, 'utf8') === SIGN;
  } catch { return false; }
};

/** A fresh, empty folder of the run's at `dir`, marked as such: a run's own folder from before is wiped first; any
 *  other folder already there is refused, never touched. */
export function claim(dir: string, what = 'folder') {
  const d = check(dir, what);
  if (existsSync(d)) {
    if (!ours(d)) throw new Error(`refusing: ${d} exists and isn't a journeys run's (no ${MARK}); choose a new path or remove it yourself`);
    wipe(d);
  }
  mkdirSync(dirname(d), {recursive: true});
  mkdirSync(d, {mode: 0o700});  // not recursive: this call made it, or it throws
  writeFileSync(join(d, MARK), SIGN);
  return d;
}

/** Deletes `dir` only if it is a run's own (marked); anything else is left as it is. */
export function release(dir: string, what = 'folder') {
  const d = check(dir, what);
  if (existsSync(d) && ours(d)) wipe(d);
}

// a run's containers are removed before (setup.ts endRun); a crashed run's may leave files a container wrote under a
// sub-uid, which only podman's user namespace can remove: say so rather than half-delete
function wipe(d: string) {
  try { rmSync(d, {recursive: true, force: true}); } catch (e) {
    throw new Error(`could not remove the run's ${d} (${(e as Error).message}); \`podman unshare rm -rf ${d}\` removes what a container left`);
  }
}
