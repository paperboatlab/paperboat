// The rows of the bar's runtimes key (the kit's RuntimesKey): one for each instance paperboatd holds, with what it
// runs and who uses it. A kernel that is up is drawn running, as the Runtimes page draws it.
import type {Runtime as Row} from '@paperboatlab/ui';
import type {Lease, Runtime} from '@paperboat/client/browser';

export function runtimeRows(leases: Lease[], runtimes: Runtime[], label: (app: string) => string, interrupt?: (id: string) => void): Row[] {
  return leases
    .filter(l => l.state !== 'exited' && l.state !== 'failed')
    .map(l => {
      const [name, pinned = ''] = l.runtime.split('@');
      const version = runtimes.find(r => r.name === name)?.version ?? pinned;
      return {
        id: l.id,
        name: `${name} ${version}`.trim(),
        lang: l.runtime,
        state: l.state === 'starting' || l.state === 'building' ? 'starting' : l.state === 'idle' ? 'idle' : 'busy',
        kind: l.mode === 'exec' ? 'command' : l.mode,
        via: l.backend === 'native' ? 'no sandbox' : l.backend,
        up: l.uptime_s,
        idle: l.state === 'idle' ? l.idle_s : undefined,
        note: label(l.owner.split(':')[0]!),
        onInterrupt: interrupt && l.mode === 'session' ? () => interrupt(l.id) : undefined,
      } satisfies Row;
    });
}
