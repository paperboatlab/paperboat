// Release notes (paperboat#750): links to a release's own page on GitHub, from what the Launcher knows already (`app
// list`'s release_pages, `update --check`'s newest, `about`'s release_page), so nothing new is asked. An address goes
// only to the browser, only as https, and only when it is on the app's own repository. Plain TypeScript, tested on its
// own (test/releasePage.test.ts).

import type {App} from '@paperboat/client/browser';
import {shortVersion, type Candidate} from './channel.ts';

export const PAPERBOAT_REPO = 'paperboatlab/paperboat';

/** `url` when it is the https page of a release on `repo` (a GitHub URL, or owner/name as the CLI reads it); else null:
 *  no link that leads elsewhere. */
export function releasePage(url: unknown, repo: string): string | null {
  if (typeof url !== 'string' || !repo) return null;
  try {
    const at = new URL(url),
      of = new URL(repo.includes('://') ? repo : `https://github.com/${repo}`);
    const path = of.pathname.replace(/\/$/, '').replace(/\.git$/, '');
    const own =
      at.protocol === 'https:' &&
      !at.username &&
      !at.password &&
      at.host === of.host &&
      path !== '' &&
      at.pathname.toLowerCase().startsWith(`${path.toLowerCase()}/releases/tag/`);
    return own ? at.href : null;
  } catch {
    return null;
  }
}

/** The release notes a card's menu offers: the offered version's first, then the installed one's. None for an app from
 *  a folder, a file or a checkout, and none for a version whose release isn't known. */
export function noteRows(
  a: Pick<App, 'installed' | 'source' | 'repo' | 'release_pages'>,
  offer: Candidate | null,
): {label: string; url: string}[] {
  if (!a.installed || a.source === 'checkout' || a.source === 'file' || a.source === 'folder') return [];
  return [offer, {version: a.installed.version}].flatMap(c => {
    const url = c && releasePage(a.release_pages?.[c.version], a.repo);
    return url ? [{label: `Release notes ${shortVersion(c)}`, url}] : [];
  });
}
