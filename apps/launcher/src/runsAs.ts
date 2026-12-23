// What runs a runtime here, in the words of the Runtimes page's row and the app cards (QA on a Mac, 2026-12-15:
// "python 3.12 · ready" while the host's /usr/bin/python3, 3.9.6, was what ran). Only the backends that run its sessions
// count (`sessions`: on a Mac a container didn't before paperboat#1), the first in paperboatd's order that can run it: an
// engine's image's version, ready, its machine to start or not pulled yet; natively, the host's own interpreter's
// version, which paperboatd reads (`version` of the native backend); else what it lacks.
import type {Runtime, RuntimeList} from '@paperboat/client/browser';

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

/** A runtime's program by the name people know it. */
const known = (r: Runtime) => (({julia: 'Julia', python: 'Python', omc: 'OpenModelica'}) as Record<string, string>)[r.name] ?? r.name;

/** The program that runs a runtime natively, with its version (major.minor). */
function program(r: Runtime): string {
  const version = r.backends.native?.version?.match(/^\d+(\.\d+)?/)?.[0];
  return version ? `${known(r)} ${version}` : known(r);
}

/** `remote`: the runtimes of a remote hub, so what is here is the hub's server, not this computer. */
export function runsAs(r: Runtime, order: string[] = ORDER, remote = false): string {
  const name = runsOn(r, order);
  const b = name ? r.backends[name] : undefined;
  if (!b) return `${r.version} · can't run here`;
  if (name === 'native') return remote ? `uses ${program(r)} on the hub's server` : `uses this computer's ${program(r)}`;
  if (b.ready) return `${r.version} · ready`;
  if (b.starts_machine) return `${r.version} · starts its machine`; // whether its image is there isn't known
  return `${r.version} · not downloaded`;
}

/** What a runtime that can't run here lacks, for the hint on those words. */
export function needs(r: Runtime, remote = false): string {
  const host = r.backends.native ? `, or ${known(r)} on ${remote ? "the hub's server" : 'this computer'}` : '';
  return `Needs Podman or Docker${host}`;
}

/** An app card's runtime ("python@3.12"): what runs it here, as runsAs says; as the app pins it until paperboatd said.
 *  Natively the program is the computer's own, so that is what it names: "this computer's Python 3.15". */
export function runtimeTag(id: string, runtimes?: Runtime[], order?: string[], remote = false): string {
  const [name, version] = id.split('@');
  const r = runtimes?.find(x => x.name === name);
  if (!r) return `${name} ${version ?? ''}`.trim();
  if (runsOn(r, order) !== 'native') return `${name} ${runsAs(r, order)}`;
  return remote ? `${program(r)} on the hub's server` : `this computer's ${program(r)}`;
}

type Backend = RuntimeList['backends'][number];

/** A backend's line under the runtimes, in words: its name, what it is, and the CLI's own terms as hints. */
export function backendWords(b: Backend, remote = false): {name: string; hint?: string; detail: string; more?: string} {
  const native = b.name === 'native';
  const name = native ? (remote ? "the hub's server" : 'this computer') : b.name;
  const hint = native ? `native: ${remote ? "the server's" : 'your'} own programs, no sandbox` : undefined;
  if (!b.available) return {name, hint, detail: b.installed ? 'installed, not running' : 'not installed', more: b.reason || undefined};
  if (native)
    return {
      name,
      hint,
      detail: `${remote ? 'its' : "your computer's"} programs, no sandbox`,
      more: b.detail?.includes('Landlock') ? 'Read-only folders are held by Landlock' : undefined,
    };
  const vm = b.vm && b.vm !== b.name ? b.vm : '';
  const asWhom = b.rootless ? (remote ? 'not as root' : 'runs as you') : '';
  const terms = [b.rootless && 'rootless', b.selinux && 'SELinux on'].filter(Boolean).join(', ');
  const version = b.detail?.replace(`${b.name} `, ''); // "podman 6.2.1": the row names the engine already
  return {name, hint, detail: [version, vm, asWhom].filter(Boolean).join(' · '), more: terms || undefined};
}

/** The ways a runtime is used, as people would say them: "sessions · stations · commands". */
export const modeWords = (modes: string[]) =>
  modes.map(m => (({session: 'sessions', station: 'stations', exec: 'commands'}) as Record<string, string>)[m] ?? m).join(' · ');
