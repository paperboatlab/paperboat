// A results file (.pbr) the Launcher is handed (the Results format, stage 9): `paperboat-launcher motor-step.pbr`, the
// desktop's Open with, or a second start's command line. No app owns .pbr, every app views it (apps.toml `views`), and
// it opens in the app that wrote it, its manifest's origin.app (the kit's resultsOwner); the Launcher is no app, so
// else: a script's in Julix, then the first installed app that views pbr, in apps.toml's order. Pure; main.ts opens it.
import {isAbsolute, resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {resultsOwner, type AppEntry} from '@paperboatlab/ui/morph';

/** An app as `paperboat app list --json` gives it: `installed` null when it isn't. */
export type ListedApp = AppEntry & {installed?: unknown};

// the switches that take a value: their value is never the file
const VALUED = new Set(['--open', '--title', '--page', '--runtime']);

/** The .pbr a command line names (a path, or a file:// URL as the desktop's %U gives it), absolute against `cwd`; or
 *  null. The first one, when there are several. */
export function pbrArg(argv: readonly string[], cwd = process.cwd()): string | null {
  for (let i = 1; i < argv.length; i++) {
    const a = argv[i];
    if (VALUED.has(a)) {
      i++;
      continue;
    }
    if (a.startsWith('-') || !/\.pbr$/i.test(a) || (/^[a-z][a-z0-9+.-]+:/i.test(a) && !a.startsWith('file:'))) continue;
    try {
      const p = a.startsWith('file:') ? fileURLToPath(a) : a;
      return isAbsolute(p) ? p : resolve(cwd, p);
    } catch {
      continue; // a URL that isn't a local file's
    }
  }
  return null;
}

/** The installed app a results file opens in: the one that wrote it (`origin`), a script's in Julix, else the first
 *  that views pbr; undefined when none is installed. */
export function resultsApp<A extends ListedApp>(origin: string | undefined, apps: readonly A[]): A | undefined {
  const here = apps.filter(a => a.installed != null);
  return (
    resultsOwner(origin, here) ??
    (origin === 'script' ? here.find(a => a.name === 'julix') : undefined) ??
    here.find(a => a.views?.includes('pbr'))
  );
}

/** The app's page on the file's folder (`paperboat app open <app> <folder> --no-open`'s url) with the file to open. */
export function withOpen(url: string, file: string): string {
  const u = new URL(url);
  u.searchParams.set('open', file);
  return u.href;
}
