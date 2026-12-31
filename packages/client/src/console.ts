// What Paperboat does on this computer, for the Launcher's Console (docs/control.md "Console"): the lines paperboatd
// passes on, put together as one entry a command.

import type {Job} from './client.ts';
import {hubWords, packageNote, refusalReason, type PackagesChanged} from './packages.ts';

export interface ConsoleLine {
  /** A line with a number the reader has takes that line's place. */
  seq: number;
  /** When paperboatd got it, ms since 1970. */
  at: number;
  run: string;
  from: string;
  kind: 'cmd' | 'out' | 'progress' | 'ok' | 'failed';
  text: string;
  /** What the run was started with in PAPERBOAT_RUN. */
  of?: string;
  /** The fields of packages.changed or packages.failed, on the last line of a command that made or refused one. */
  change?: Record<string, unknown>;
  /** Which following of paperboatd it came on, counted: a run heard only on an earlier one has no end to wait for. */
  stream: number;
}

export const CONSOLE_LINES = 500;
/** The tag of a command typed in the Console starts with this, so that its run reads "you" wherever it is shown. */
export const TYPED = 'you-';

/** `lines` with `more` taken in, the newest CONSOLE_LINES of them. */
export function takeLines(lines: ConsoleLine[], more: ConsoleLine[]): ConsoleLine[] {
  const key = (l: ConsoleLine) => `${l.run} ${l.seq}`;
  const at = new Map(lines.map((l, i) => [key(l), i]));
  const out = [...lines];
  for (const l of more) {
    const i = at.get(key(l));
    if (i === undefined) at.set(key(l), out.push(l) - 1);
    else out[i] = l;
  }
  return out.slice(-CONSOLE_LINES);
}

export interface ConsoleEntry {
  /** The same for a typed command before paperboatd tells of it and after. */
  key: string;
  at: number;
  /** "you" (typed in the Console), "launcher", "terminal", else the app's name. */
  who: string;
  /** The command, as typed. */
  command: string;
  /** What it printed; `progress`: a line that changes in place. */
  output: {key: string; text: string; progress: boolean}[];
  running: boolean;
  end?: {failed: boolean; text: string};
  /** For an unknown word an app adds: the app to install. */
  app?: string;
}

const whoOf = (from: string, typed?: string) =>
  typed ? 'you' : !from || from === 'terminal' || from.startsWith('tui:') ? 'terminal' : from;

/** How a run that paperboatd told of ended, in a sentence: the package news' own words, else why it failed, else its last
 *  line (taken out of `output`), else "done". */
function endOf(line: ConsoleLine, output: ConsoleEntry['output']): {failed: boolean; text: string} {
  const change = line.change;
  if (line.kind === 'failed') {
    if (change && 'why' in change) {
      const why = String(change.why);
      const note = packageNote({...change, event: 'packages.failed'});
      // the sentence has one line of why: where there are more, all of them stand above it, as a terminal says them
      const words = why.split('\n').flatMap(l => (l.trim() ? [l.replace(/^paperboat: /, '')] : []));
      if (words.length > 1) output.push(...words.map((text, i) => ({key: `why-${i}`, text, progress: false})));
      return {failed: true, text: [note?.title, refusalReason(why)].filter(Boolean).join(' · ')};
    }
    return {failed: true, text: line.text || 'stopped'};
  }
  if (change && !('why' in change)) {
    const e = {...change, event: 'packages.changed'} as unknown as PackagesChanged;
    const note = packageNote(e);
    return {failed: false, text: [note?.title, hubWords(e.hub).replace(/ · $/, '')].filter(Boolean).join(' · ')};
  }
  return {failed: false, text: output.at(-1)?.progress === false ? output.pop()!.text : 'done'};
}

/** A program's text as a person reads it where no terminal draws it: no ANSI sequences or control characters, a line
 *  rewritten with \r in its last state. The CLI does this to the lines it passes to paperboatd (src/cli/console.cpp
 *  `plain`); this is for what gets here as the program wrote it: a log, and what paperboatd never had. */
export const plainText = (text: string) =>
  text
    .replace(/\r+(?=\n|$)/g, '')
    .replace(/[^\n]*\r/g, '')
    // biome-ignore lint/suspicious/noControlCharactersInRegex: they are what it takes out
    .replace(/\x1b(?:\[[0-?]*[ -/]*[@-~]|\][^\x07\x1b\n]*(?:\x07|\x1b\\)?|[ -/]*[0-~])|[\x00-\x08\x0b-\x1f\x7f]/g, '');

/** The words of a finished job, for a command paperboatd told nothing of: what only looks, and a hub's own commands. */
const resultWords = (result: unknown) =>
  typeof result === 'string' ? plainText(result).replace(/\n$/, '') : result == null ? '' : JSON.stringify(result, null, 2);

/** The Console's entries, the newest last: the runs of `lines`, and the commands typed here (`jobs` with a TYPED tag)
 *  that paperboatd has told nothing of. `stream`: the following that is on now; `since`: cleared then. */
export function consoleEntries(lines: ConsoleLine[], jobs: Job[], {stream = 0, since = 0} = {}): ConsoleEntry[] {
  const runs = new Map<string, ConsoleLine[]>();
  for (const l of lines) {
    if (l.at <= since) continue;
    const run = runs.get(l.run);
    if (run) run.push(l);
    else runs.set(l.run, [l]);
  }
  const typed = new Map(jobs.filter(j => j.tag?.startsWith(TYPED)).map(j => [j.tag!, j]));
  const told = new Set<string>(); // the tags of the typed commands that have a run
  const entries: ConsoleEntry[] = [...runs].map(([run, its]) => {
    const of = its.find(l => l.of)?.of;
    const tag = of?.startsWith(TYPED) ? of : undefined;
    const job = tag ? typed.get(tag) : undefined;
    if (tag) told.add(tag);
    const output = its
      .filter(l => l.kind === 'out' || l.kind === 'progress')
      .map(l => ({key: String(l.seq), text: l.text, progress: l.kind === 'progress'}));
    const last = its.find(l => l.kind === 'ok' || l.kind === 'failed');
    const end = last ? endOf(last, output) : job?.state === 'failed' ? {failed: true, text: plainText(job.error ?? '')} : undefined;
    // paperboatd keeps no printing of a script or a station: what was typed here shows what it printed all the same
    if (job?.state === 'done' && !its.some(l => l.kind === 'out')) {
      const said = resultWords(job.result);
      if (said) output.push({key: 'said', text: said, progress: false});
    }
    return {
      key: tag ?? run,
      at: its[0].at,
      who: whoOf(its[0].from, tag),
      command: its.find(l => l.kind === 'cmd')?.text ?? job?.line ?? '',
      output,
      running: !end && (!job || job.state === 'running') && its.some(l => l.stream === stream),
      end,
      app: job?.app,
    };
  });
  for (const job of typed.values()) {
    if (told.has(job.tag!) || job.started <= since) continue;
    const said = job.state === 'running' ? plainText(job.output.at(-1) ?? '') : job.state === 'done' ? resultWords(job.result) : '';
    entries.push({
      key: job.tag!,
      at: job.started,
      who: 'you',
      command: job.line,
      output: said ? [{key: 'said', text: said, progress: false}] : [],
      running: job.state === 'running',
      end:
        job.state === 'failed'
          ? {failed: true, text: plainText(job.error ?? '')}
          : job.state === 'done' && !said
            ? {failed: false, text: 'done'}
            : undefined,
      app: job.app,
    });
  }
  return entries.sort((a, b) => a.at - b.at);
}
