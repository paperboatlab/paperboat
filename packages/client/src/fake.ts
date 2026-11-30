// A transport for tests: answers by command line, records what was called.

import {CliError, type Transport} from './error.ts';

export type Answer = unknown | ((argv: string[], onLine?: (l: string) => void, json?: boolean) => unknown);

export function fakeTransport(answers: Record<string, Answer>): Transport & {calls: string[]; emit(item: unknown): void; endStreams(): void; streams(): number} {
  const streams = new Set<(item: unknown) => void>();
  const ends = new Set<() => void>();
  const calls: string[] = [];
  return {
    calls,
    emit: item => streams.forEach(f => f(item)),
    async call(argv, onLine, json = true) {
      const key = argv.join(' ');
      calls.push(key);
      const words = Object.keys(answers).filter(k => key === k || key.startsWith(k + ' ')).sort((a, b) => b.length - a.length)[0];
      if (words === undefined) throw new CliError(`no command '${argv[0]}' · paperboat help lists them`, 2);
      const a = answers[words];
      return typeof a === 'function' ? a(argv, onLine, json) : structuredClone(a);
    },
    stream(_argv, onItem) {
      streams.add(onItem);
      let end = () => {};
      const done = new Promise<void>(r => (end = r));
      ends.add(end);
      return {stop: () => (streams.delete(onItem), ends.delete(end), end()), done};
    },
    /** How many streams are open. */
    streams: () => ends.size,
    /** Every stream ends, as when paperboatd restarts. */
    endStreams: () => (streams.clear(), ends.forEach(e => e()), ends.clear()),
  };
}
