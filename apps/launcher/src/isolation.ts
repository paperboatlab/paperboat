// What the Runtimes page says of isolation: only what the thing that runs it really does. A native process has no
// sandbox. A container gets paperboatd's flags (isolation_flags, src/lib/backend_oci.cpp), and an app's lease may ask
// for more (docs/control.md, "policy"): nothing asks the user first, so no words here say they approved.

/** The lines of the Isolation card for a runtime a container runs, each with what does it, where one flag or path does. */
export function containerChecks(rootless: boolean, packages: boolean, remote = false): [string, string?][] {
  return [
    ['No network, unless an app asks', '--network=none'],
    ['Read-only system, scratch in memory', '--read-only'],
    ['No capabilities, no new privileges', '--cap-drop=all'],
    [remote ? "Runs as the server's user, not root" : 'Runs as you, not root', rootless ? 'rootless' : '--user'],
    ['Project read-only, unless an app asks', '/work/project:ro'],
    ...(packages ? [['Packages in their own volume'] as [string]] : []),
  ];
}

/** A running lease's Isolation tag. Natively there is no sandbox for a policy to weaken, so none is listed. */
export function isolationTag(l: {backend: string; weakened?: unknown}): {text: string; title?: string; ask?: boolean} {
  if (l.backend === 'native') return {text: 'no sandbox', title: 'Runs without a sandbox'};
  const more = l.weakened as string[] | undefined;
  if (more?.length) return {text: `+\u00a0${more.join(', ')}`, title: 'More than the default: its app asked for it', ask: true};
  return {text: 'sandboxed'};
}
