// What a container engine is doing, from paperboatd's events and its `backends` (docs/control.md): the states the
// Launcher's Runtimes page draws as the apps draw them in their toasts (the words are the kit's, `engineNews`). No words
// here, only the state of each engine: starting its machine, its machine failed to start, it has no machine yet, or
// the machine is being made (a running `runtime machine init` job, whose progress lines the CLI prints).
import type {Job} from './client.ts';
import type {RuntimeEvent, RuntimeList} from './types.ts';

export type EngineStatus =
  | {kind: 'starting'; engine: string; machine: string}
  | {kind: 'failed'; engine: string; machine: string; error: string}
  | {kind: 'missing'; engine: string; download: string; disk: string; command: string}
  | {kind: 'making'; engine: string; line: string};

/** The job that makes the machine (`paperboat runtime machine init`). */
export const MAKE_MACHINE = 'runtime machine init';

const str = (e: RuntimeEvent, k: string) => (typeof e[k] === 'string' ? (e[k] as string) : '');
const ENGINE_EVENTS = new Set([
  'engine.starting',
  'engine.started',
  'engine.start_failed',
  'engine.machine_missing',
  'engine.machine_made',
]);

/** Each engine that is starting, failed, missing its machine or having it made, newest events last in `events`. A
 *  backend that says so by its `reason` counts when no event has said otherwise since the Launcher opened (an engine
 *  stopped before it, or one that needs its machine from the start). A backend that is `available` now clears a failed
 *  or missing state (podman started by hand, the machine made elsewhere); one starting, or whose machine is being made,
 *  stays shown. */
export function engineStatuses(
  events: readonly RuntimeEvent[],
  backends: RuntimeList['backends'] = [],
  jobs: readonly Job[] = [],
): EngineStatus[] {
  const out = new Map<string, EngineStatus>();
  const told = new Set<string>();
  for (const e of events) {
    if (!ENGINE_EVENTS.has(e.event)) continue;
    const engine = str(e, 'engine') || 'podman';
    told.add(engine);
    if (e.event === 'engine.starting') out.set(engine, {kind: 'starting', engine, machine: str(e, 'machine')});
    else if (e.event === 'engine.start_failed')
      out.set(engine, {kind: 'failed', engine, machine: str(e, 'machine'), error: str(e, 'error')});
    else if (e.event === 'engine.machine_missing')
      out.set(engine, {
        kind: 'missing',
        engine,
        download: str(e, 'download') || '936 MB',
        disk: str(e, 'disk') || '11 GB',
        command: str(e, 'command') || 'paperboat runtime machine init',
      });
    else out.delete(engine);
  }
  for (const b of backends) {
    const was = out.get(b.name);
    if (b.available && (was?.kind === 'failed' || was?.kind === 'missing')) out.delete(b.name);
    const reason = b.reason ?? '';
    if (told.has(b.name) || b.available || !b.installed || !reason) continue;
    const size = /downloads ([\d.]+ [KMGT]B) and takes ([\d.]+ [KMGT]B)/.exec(reason);
    if (/has no machine yet/.test(reason))
      out.set(b.name, {
        kind: 'missing',
        engine: b.name,
        download: size?.[1] ?? '936 MB',
        disk: size?.[2] ?? '11 GB',
        command: 'paperboat runtime machine init',
      });
    else if (/machine .* didn't start/.test(reason))
      out.set(b.name, {
        kind: 'failed',
        engine: b.name,
        machine: /machine (\S+) didn't start/.exec(reason)?.[1] ?? '',
        error: reason.replace(/^.*didn't start: /, ''),
      });
  }
  const making = jobs.findLast(j => j.state === 'running' && j.line.trim() === MAKE_MACHINE);
  if (making) {
    const engine = [...out.values()].find(s => s.kind === 'missing')?.engine ?? 'podman';
    out.set(engine, {kind: 'making', engine, line: making.output.findLast(l => l.trim())?.trim() ?? ''});
  }
  return [...out.values()];
}
