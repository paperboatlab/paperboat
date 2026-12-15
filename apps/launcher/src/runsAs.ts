// What the Runtimes page's row says runs (QA on a Mac, 2026-12-15: "python 3.12 · ready" while the host's
// /usr/bin/python3, 3.9.6, was what ran): an image's version when one is ready; else, natively, the host's own
// interpreter's version, which paperboatd reads (`version` of the native backend); else what it lacks.
import type {Runtime} from '@paperboat/client/browser';

export function runsAs(r: Runtime): string {
  const on = Object.entries(r.backends ?? {});
  if (on.some(([n, b]) => n !== 'native' && b.usable && b.ready)) return `${r.version} · ready`;
  const native = on.find(([n, b]) => n === 'native' && b.usable && b.ready)?.[1];
  if (native) return native.version ? `${native.version} · native` : 'native';
  return `${r.version} · ${on.some(([, b]) => b.usable) ? 'not pulled' : 'no backend'}`;
}
