// The Apps page's channel and version button (VersionButton.tsx): how its version part looks and what it says, from
// what the checks found (Updates.tsx). The channel's word stands once, in the channel part, so a version of that channel
// leaves it out. Plain TypeScript, tested on its own (test/versionState.test.ts).
import {offerOf, pickOf, shortVersion, type Candidate} from './channel.ts';
import {ago} from './indexes.ts';
import {restartNeeds, type Check} from './update.ts';

/** A check's answer and when it came. */
export interface Seen {
  at: number;
  check: Check;
}

/** What the checks found. */
export interface Looked {
  /** how many checks somebody asked for are running: the quiet ones don't turn the icon */
  asked: number;
  /** why the last check failed; "" when it answered */
  failed: string;
  seen: Seen | null;
  /** `seen` came in this run of the Launcher; else it was kept from an earlier one */
  fresh: boolean;
}

export interface VersionView {
  tone: 'plain' | 'outdated' | 'restart';
  icon: 'refresh' | 'warning' | 'debug-restart';
  checking: boolean;
  /** "restart", written after the version while an installed update waits for one */
  word: '' | 'restart';
  text: string;
  /** the tooltip, a line each */
  hint: string;
  /** the screen reader's name */
  label: string;
}

/** A version as the button writes it beside `channel`'s word: on beta `0.13.0-2` for `0.13.0-beta.2`, on dev `0.13.0`
 *  for `0.13.0-dev`. A version of another channel is written in full, as the word beside it would be wrong about it. */
export function versionText(version: string, channel: string): string {
  if (channel === 'beta') return version.replace(/-beta\.(\d+)$/, '-$1');
  if (channel === 'dev') return version.replace(/-dev$/, '');
  return version;
}

export function versionView({
  launcher,
  about,
  looked: {asked, failed, seen, fresh},
  now,
}: {
  /** the Launcher that runs */
  launcher: string;
  /** `about`: the version installed, the channel, the paperboatd that runs */
  about: {paperboat: string; channel: string; daemon: {version: string} | null} | null;
  looked: Looked;
  now: number;
}): VersionView {
  const channel = about?.channel ?? '';
  const installed = about?.paperboat ?? launcher;
  // the last answer for this channel: one kept from an earlier run says only what was last seen, once a check fails
  const known = seen?.check.channel === channel && (fresh || failed) ? seen : null;
  const commit = known?.check.current === installed ? known.check.commit : undefined;
  const newest = known ? (known.check.channels ?? {[channel]: known.check.newest}) : null;
  // held against what is installed now: an update installed since the check leaves nothing to offer
  const offer = known ? offerOf(channel, {version: installed, commit}, newest) : null;
  const latest = pickOf(channel, newest);
  const write = (c: Candidate) => (c.commit ? shortVersion(c) : versionText(c.version, channel));

  const needs = restartNeeds(installed, launcher, about?.daemon?.version);
  const waits = !offer && (needs.launcher || needs.daemon);
  // the version that runs while a restart waits, else the installed one
  const text = versionText(waits && needs.launcher ? launcher : installed, channel);
  const word = waits ? 'restart' : '';
  if (asked)
    return {
      tone: 'plain',
      icon: 'refresh',
      checking: true,
      word,
      text,
      hint: 'Checking for updates',
      label: `Version ${text}, checking for updates`,
    };

  // a dev build is named with its commit: its version alone doesn't say which main it is
  const yours = `You have ${text}${commit && installed.endsWith('-dev') ? `, commit ${commit.slice(0, 7)}` : ''}`;
  const view = (tone: VersionView['tone'], icon: VersionView['icon'], hint: string[], label: string): VersionView => ({
    tone,
    icon,
    checking: false,
    word,
    text,
    hint: hint.join('\n'),
    label,
  });
  const unanswered = () => [
    'Could not check for updates',
    failed,
    ...(known && latest ? [`Last seen on ${channel}: ${write(latest)}, ${ago(new Date(known.at).toISOString(), now)}`] : []),
  ];

  if (offer) {
    const next = write(offer),
      out = `Version ${text} is outdated, ${next} is out.`;
    return failed
      ? view('outdated', 'warning', unanswered(), `${out} Could not check again. Check for updates`)
      : view('outdated', 'refresh', [`Latest on ${channel}: ${next}`, yours], `${out} Check for updates`);
  }
  if (waits) {
    const runs = needs.launcher ? `Version ${text}` : `paperboatd ${versionText(about?.daemon?.version ?? '', channel)}`;
    const next = versionText(installed, channel);
    return view(
      'restart',
      'debug-restart',
      [`${next} is installed`, needs.launcher ? 'Restart to use it' : 'Restart paperboatd to use it'],
      `${runs} runs, ${next} is installed. Restart to use it`,
    );
  }
  if (failed) return view('plain', 'warning', unanswered(), `Version ${text}, could not check for updates. Check again`);
  if (!known)
    return view(
      'plain',
      'refresh',
      [channel ? `Latest on ${channel}: not checked yet` : 'Latest version: not checked yet'],
      `Version ${text}. Check for updates`,
    );
  const newestIsYours = !!latest && (latest.commit ? latest.commit === commit : latest.version === installed);
  return view(
    'plain',
    'refresh',
    [`Latest on ${channel}: ${latest ? write(latest) : 'none yet'}`, newestIsYours ? 'You have the latest version' : yours],
    `Version ${text}${newestIsYours ? ', the latest' : ''}. Check for updates`,
  );
}
