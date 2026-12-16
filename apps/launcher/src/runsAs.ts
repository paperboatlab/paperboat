// What runs a runtime here, in the words of the Runtimes page's row and the app cards (QA on a Mac, 2026-12-15:
// "python 3.12 · ready" while the host's /usr/bin/python3, 3.9.6, was what ran). Only the backends that run its sessions
// count (`sessions`: on a Mac a container didn't before paperboat#1): an engine's image's version, ready, its machine to
// start or not pulled yet; else, natively, the host's own interpreter's version, which paperboatd reads (`version` of the
// native backend); else what it lacks.
import type {Runtime} from '@paperboat/client/browser';

// paperboatd takes an engine that can run it before native, starting its stopped machine or pulling its image
// (Manager::pick_backend): native runs only when no engine can (paperboat#715).
export function runsAs(r: Runtime): string {
  const on = Object.entries(r.backends ?? {}).filter(([, b]) => b.sessions !== false);
  const engines = on.filter(([n, b]) => n !== 'native' && b.usable).map(([, b]) => b);
  if (engines.some(b => b.ready)) return `${r.version} · ready`;
  if (engines.some(b => b.starts_machine)) return `${r.version} · starts its machine`; // whether its image is there isn't known
  if (engines.length) return `${r.version} · not pulled`;
  const native = on.find(([n, b]) => n === 'native' && b.usable && b.ready)?.[1];
  if (native) return native.version ? `${native.version} · native` : 'native';
  return `${r.version} · no backend`;
}

/** An app card's runtime ("python@3.12"): what runs it here, as runsAs says; as the app pins it until paperboatd said. */
export function runtimeTag(id: string, runtimes?: Runtime[]): string {
  const [name, version] = id.split('@');
  const r = runtimes?.find(x => x.name === name);
  return r ? `${name} ${runsAs(r)}` : `${name} ${version ?? ''}`.trim();
}
