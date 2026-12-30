// Updating Paperboat from the Launcher (pb#94, pb#61, pb#63): `update --check --json` and `update --install --yes
// --json` in words for toasts, and what a restart has to restart. The CLI does the work; nothing here installs.
import {clockTime, compareVersions} from '@paperboatlab/ui';
import type {Lease, Session} from '@paperboat/client/browser';
import {offerOf, shortVersion, type Candidate} from './channel.ts';
import {say, type Said} from './messages.ts';

/** `update --check --json` */
export interface Check {
  channel: string;
  current: string;
  /** the commit this Paperboat was built from; "" when unknown */
  commit?: string;
  /** the channel's newest: a release, or on dev main's newest commit ({version: "main 0123456", commit, url}) */
  newest: {version: string; url: string; commit?: string} | null;
  /** each channel's newest, for the one rule (channel.ts offerOf) */
  channels?: Partial<Record<string, string | Candidate | null>>;
  update: boolean;
  /** --install can install it here (Paperboat is from a package); absent when there is nothing newer, and on dev */
  installable?: boolean;
}

/** What the check offers, by the rule the app cards follow too (channel.ts): null when the channel has nothing newer. */
export const checkOffer = (c: Check): Candidate | null =>
  offerOf(c.channel, {version: c.current, commit: c.commit}, c.channels ?? {[c.channel]: c.newest});

/** `update --install --yes --json`, once it installed */
export interface Installed extends Check {
  installed?: string;
  files?: string[];
  /** the paperboatd that ran; `restarted`: stopped once installed, as nothing ran in it (the next ask starts the new one) */
  daemon?: {version: string; older: boolean; instances: Lease[]; restarted?: boolean} | null;
}

/** Settings › Launcher › Automatic updates: never installs on its own. */
export type AutoUpdate = 'off' | 'ask';
/** "Check and ask" looks this often (and once at start). */
export const CHECK_EVERY_MS = 6 * 3600_000;
/** The Launcher looks by itself no more often than this. */
export const LOOK_EVERY_MS = 10 * 60_000;
/** Whether an open Launcher looks by itself now, after its first check: when it is brought to the front (`front`), and
 *  when no check has answered for six hours. By the clock, which goes on while the computer sleeps, as a timer does not.
 *  `tried` and `answered`: when the last check began, and the last one that answered. */
export const lookDue = (now: number, {tried, answered}: {tried: number; answered: number}, front: boolean) =>
  tried > 0 && now - tried >= LOOK_EVERY_MS && (front || now - answered >= CHECK_EVERY_MS);

/** The check as a toast's words (the catalogue's, messages.ts), never the CLI's text (pb#63). */
export function checkWords(c: Check, offer = checkOffer(c)): Said {
  if (offer?.commit) return say('launcher.msg.update-main', {commit: shortVersion(offer), version: c.current});
  if (offer) return say('launcher.msg.update-out', {newest: offer.version, version: c.current, channel: c.channel});
  if (c.channel === 'dev' && c.commit) return say('launcher.msg.update-dev', {version: c.current});
  if (!c.newest) return say('launcher.msg.update-none-yet', {channel: c.channel, version: c.current});
  return say('launcher.msg.up-to-date', {version: c.current, channel: c.channel});
}

/** The one key an update offers, as an app's card has it: "Update to 0.7.1", "Update to main 0123456". */
export const updateLabel = (offer: Candidate) => `Update to ${shortVersion(offer)}`;

// paperboat-launcher-0.2.0-beta.10.x86_64.rpm → paperboat-launcher: short enough for a toast
const pkgName = (file: string) => /^(paperboat(?:-[a-z]+)?)[-_]\d/.exec(file)?.[1] ?? file;

/** A progress line of `update --install` (its stderr) in words, or null for the installer's own lines. */
export function progressWords(line: string): string | null {
  let m = /^downloading (\S+?)(?:: ([\d.]+) of ([\d.]+) MB)?$/.exec(line);
  if (m) return m[2] ? `Downloading ${pkgName(m[1])}: ${m[2]} of ${m[3]} MB` : `Downloading ${pkgName(m[1])}`;
  if ((m = /^checked (\S+): SHA-256 matches/.exec(line))) return `${pkgName(m[1])}: SHA-256 checked`;
  if (/^installing: /.test(line)) return 'Installing: the system asks for your password';
  return null;
}

/** Why the check failed, without the CLI's "could not check for updates: ", which is the toast's title already (pb#687). */
export const checkError = (error = '') => error.replace(/^(paperboat: )?could not check for updates: /i, '');

/** What a restart restarts once `cli` is the version on disk: the Launcher when it runs an older one, paperboatd
 *  when it does. A checkout's Launcher is 0.2.0-dev, as its CLI: never older than a 0.2.0 beta. */
export function restartNeeds(cli: string, launcher: string, daemon?: string | null) {
  const older = (v: string) => compareVersions(cli, v) > 0;
  return {launcher: older(launcher), daemon: !!daemon && older(daemon)};
}
export type Needs = ReturnType<typeof restartNeeds>;

/** Whether the CLI on disk is older than this Launcher by MAJOR.MINOR (#544): on macOS the dmg and the pkg are installed
 *  apart, so the Launcher can run over a CLI that lacks the commands it and the apps call, and every app then fails in
 *  ways that point elsewhere. A patch behind is no drift. A checkout (`-dev`, either side) is exempt, as restartNeeds
 *  treats it. */
export function cliBehind(cli: string, launcher: string): boolean {
  if (/-dev\b/.test(cli) || /-dev\b/.test(launcher)) return false;
  const minor = (v: string) => /^(\d+)\.(\d+)/.exec(v)?.slice(1).map(Number);
  const [c, l] = [minor(cli), minor(launcher)];
  return !!c && !!l && (c[0] < l[0] || (c[0] === l[0] && c[1] < l[1]));
}

// a warm station that idles holds nobody's work
const alive = (l: Lease) => l.state === 'running' || l.state === 'starting';

/** What restarting paperboatd ends, one line each: its instances, with the app that holds each. */
export function endsWords(instances: Lease[], sessions: Session[]): string[] {
  return instances.filter(alive).map(l => {
    const who = sessions.find(s => s.app === l.owner || s.project === l.project);
    return `${l.runtime.replace('@', ' ')}${who ? ` for ${who.app}` : l.owner ? ` for ${l.owner}` : ''}${l.project ? ` on ${l.project}` : ''}`;
  });
}
export const running = (instances: Lease[]) => instances.filter(alive).length;

/** What the Apps page says when GitHub didn't answer the last ask (`app list`'s `stale`): the limit, or no network; and when the
 *  CLI asks again. The releases shown are the last it read. */
export const lateWords = (stale: {reason: 'limit' | 'offline'; retry: number} | null | undefined): string => {
  if (!stale) return '';
  const at = clockTime(stale.retry * 1000);
  return stale.reason === 'limit' ? `GitHub limit reached, retrying at ${at}` : `GitHub out of reach, retrying at ${at}`;
};
