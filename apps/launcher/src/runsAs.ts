// What runs a runtime here, in the words of the Runtimes page's row and the app cards (QA on a Mac, 2026-12-15:
// "python 3.12 · ready" while the host's /usr/bin/python3, 3.9.6, was what ran). Only the backends that run its sessions
// count (`sessions`: on a Mac a container didn't before paperboat#1), the first in paperboatd's order that can run it: an
// engine's image's version, ready, its machine to start or not pulled yet; natively, the host's own interpreter's
// version, which paperboatd reads (`version` of the native backend); else what it lacks.
import type {Runtime} from '@paperboat/client/browser';

// paperboatd tries the backends in its order (`order` of runtimes.list; Manager::pick_backend) and takes the first that
// can run it: an engine even with its machine stopped or its image not pulled (paperboat#715), native only with the
// host's program there. PAPERBOAT_BACKENDS=native leaves native alone in it, whatever engines are here.
const ORDER = ['podman', 'docker', 'native']; // paperboatd's own, when it doesn't say

export function runsOn(r: Runtime, order: string[] = ORDER): string | undefined {
  return order.find(name => {
    const b = r.backends?.[name];
    return b && b.sessions !== false && b.usable && (name !== 'native' || b.ready);
  });
}

/** The program that runs a runtime natively, by the name people know it, with its version (major.minor). */
function program(r: Runtime): string {
  const name = ({julia: 'Julia', python: 'Python', omc: 'OpenModelica'} as Record<string, string>)[r.name] ?? r.name;
  const version = r.backends.native?.version?.match(/^\d+(\.\d+)?/)?.[0];
  return version ? `${name} ${version}` : name;
}

/** `whose`: "this computer's", or "the server's" for a remote hub's runtimes. */
export function runsAs(r: Runtime, order: string[] = ORDER, whose = "this computer's"): string {
  const name = runsOn(r, order);
  const b = name ? r.backends[name] : undefined;
  if (!b) return `${r.version} · no backend`;
  if (name === 'native') return `uses ${whose} ${program(r)}`;
  if (b.ready) return `${r.version} · ready`;
  if (b.starts_machine) return `${r.version} · starts its machine`; // whether its image is there isn't known
  return `${r.version} · not pulled`;
}

/** An app card's runtime ("python@3.12"): what runs it here, as runsAs says; as the app pins it until paperboatd said.
 *  Natively the program is the computer's own, so that is what it names: "this computer's Python 3.15". */
export function runtimeTag(id: string, runtimes?: Runtime[], order?: string[], whose = "this computer's"): string {
  const [name, version] = id.split('@');
  const r = runtimes?.find(x => x.name === name);
  if (!r) return `${name} ${version ?? ''}`.trim();
  return runsOn(r, order) === 'native' ? `${whose} ${program(r)}` : `${name} ${runsAs(r, order)}`;
}
