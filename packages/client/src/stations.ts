// Scoped station model and classification (browser-safe: no Node imports).
import {isPathWithinRoot} from './hub.ts';

export type StationKind = 'builtin' | 'example' | 'package' | 'custom-pst';

/** Shape returned by `paperboat station list --json`. */
export interface RawStation {
  name: string;
  description?: string;
  dir?: string;
  language?: string;
  port?: number;
  source?: 'builtin' | 'installed' | 'example' | 'package' | string;
  package?: string;
}

/** A custom `.pst` station file discovered inside a hub folder. */
export interface DiscoveredPstStation {
  name: string;
  /** Hub-relative POSIX path (e.g. `stations/pump.pst` or `pump.pst`). */
  relPath: string;
  /** Absolute path for local hubs only; omitted on remote hubs. */
  path?: string;
  size: number;
  modifiedAt: string;
}

export interface RawExampleRef {
  id: string;
  path?: string;
  package?: string | null;
  kind?: string;
}

export interface ScopedStation {
  name: string;
  description: string;
  /** Absolute directory/file path for local scope; hub-relative path on remote scope. */
  path: string;
  /** Hub-relative POSIX path when this is a custom `.pst` station inside a hub. */
  relPath?: string;
  language: string;
  port?: number;
  kind: StationKind;
  package?: string;
  size?: number;
  modifiedAt?: string;
  /** True when this station can be managed file-wise (create/rename/delete `.pst` in the active hub). */
  editable: boolean;
}

/**
 * Merge built-in and example/package-shipped stations with hub-local custom `.pst` files.
 * - When `hubActive` is true: always includes `builtin`, `example`, and `package` stations,
 *   plus discovered hub `.pst` files as `custom-pst`. Non-hub user-installed stations are excluded
 *   from the custom list so custom stations stay scoped to the selected hub.
 * - When `hubActive` is false: preserves current machine-user behavior (`builtin` + `installed`).
 */
export function mergeScopedStations(
  base: readonly RawStation[],
  pstFiles: readonly DiscoveredPstStation[],
  examples: readonly RawExampleRef[] = [],
  opts: {hubActive: boolean; remote?: boolean} = {hubActive: false},
): ScopedStation[] {
  const out: ScopedStation[] = [];
  const examplePaths = examples.map(e => e.path).filter((p): p is string => Boolean(p));

  for (const s of base) {
    let kind: StationKind;
    if (s.source === 'builtin') kind = 'builtin';
    else if (s.source === 'example') kind = 'example';
    else if (s.source === 'package' || s.package) kind = 'package';
    else if (s.dir && examplePaths.some(ep => isPathWithinRoot(s.dir!, ep))) kind = 'example';
    else kind = 'custom-pst';

    if (opts.hubActive && kind === 'custom-pst') continue;

    out.push({
      name: s.name,
      description: s.description ?? '',
      path: opts.remote
        ? s.source === 'builtin'
          ? `builtin:${s.name}`
          : s.package
            ? `package:${s.package}/${s.name}`
            : s.name
        : (s.dir ?? ''),
      language: s.language ?? 'cpp',
      ...(s.port !== undefined ? {port: s.port} : {}),
      kind,
      ...(s.package ? {package: s.package} : {}),
      editable: !opts.hubActive && kind === 'custom-pst' && !opts.remote,
    });
  }

  if (opts.hubActive) {
    for (const f of pstFiles) {
      out.push({
        name: f.name,
        description: f.relPath,
        path: opts.remote ? f.relPath : (f.path ?? f.relPath),
        relPath: f.relPath,
        language: 'pst',
        kind: 'custom-pst',
        size: f.size,
        modifiedAt: f.modifiedAt,
        editable: true,
      });
    }
  }

  return out;
}
