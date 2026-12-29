// What a guest of a shared hub is told of the computer that shares it. The command decides what they may know
// (`paperboat list --guest <hub folder>`); every other answer names only what that list has.
import {isPathWithinRoot} from '@paperboat/client';

/** A row of the list as a guest gets it: something this server has, that a search can find. */
export interface GuestRow {
  id: string;
  kind: string;
  label: string;
  description: string;
  alias: string[];
  /** What has to be picked for it, when something has to be. */
  on?: string[];
  /** The app it is of or opens in, and the package that brings it. */
  app?: string;
  package?: string;
  installed: true;
}

type Row = Record<string, unknown>;
const isRow = (v: unknown): v is Row => !!v && typeof v === 'object' && !Array.isArray(v);
const rowsOf = (v: unknown): Row[] => (Array.isArray(v) ? v.filter(isRow) : []);
/** These fields of an answer, and none that the CLI grows later. */
const only = (r: Row, ...keys: string[]): Row => Object.fromEntries(keys.filter(k => r[k] !== undefined).map(k => [k, r[k]]));

/** The list could not be read, so nothing can be said of what rests on it: an empty answer would be "there is nothing". */
export class ListUnread extends Error {
  constructor(message = 'The server could not read what it has. Try again, or tell the person who shares the hub.') {
    super(message);
  }
}

/**
 * The CLI's answers as a guest gets them. `list` is `paperboat list --guest <root>` (null when it could not be read: a guest is
 * then told of the shared apps and the built-in stations alone, and of the rest that it could not be read), `served` the apps
 * this hub is shared in, which a guest uses whatever they came from.
 */
export function guestAnswers(list: unknown, served: readonly {name: string}[], root?: string) {
  const read = () => {
    if (!Array.isArray(list)) throw new ListUnread();
  };
  const known = rowsOf(list).filter(r => r.installed === true) as unknown as GuestRow[]; // a guest installs nothing
  const ids = new Set(known.map(r => r.id));
  const packages = new Set(known.map(r => r.package));
  const isServed = (name: unknown) => served.some(a => a.name === name);
  const app = (name: unknown) => isServed(name) || ids.has(`app:${name}`);
  const pkg = (name: unknown): name is string => typeof name === 'string' && packages.has(name);
  /** `julia@1.11` or `julia`. */
  const runtime = (id: unknown) => typeof id === 'string' && ids.has(`runtime:${id.split('@')[0]}`);
  /** Who takes a kind of app package: Paperboat, a runtime (`runtime julia`) or an app. */
  const taker = (by: unknown) =>
    by === 'paperboat' || (typeof by === 'string' && by.startsWith('runtime ') ? runtime(by.slice(8)) : app(by));
  const inHub = (path: unknown) => typeof path === 'string' && !!root && isPathWithinRoot(path, root);

  const addon = (a: Row): Row => ({
    ...only(a, 'kind', 'name', 'version', 'commit', 'state', 'app', 'added', 'source'),
    by: taker(a.by) ? a.by : '',
    owner: pkg(a.owner) ? a.owner : '',
    owners: (Array.isArray(a.owners) ? a.owners : []).filter(pkg),
    goes_to: isRow(a.goes_to) && taker(a.goes_to.by) ? only(a.goes_to, 'by', 'label') : null,
  });

  return {
    list(): GuestRow[] {
      read();
      return known;
    },

    /** `app list`: the installed apps. Of a shared one that isn't Paperboat's: its name, version and what it opens. */
    apps: (raw: unknown): Row[] =>
      rowsOf(raw)
        .filter(a => app(a.name) && isRow(a.installed))
        .map(a => ({
          ...only(a, 'name', 'label', 'description', 'repo', 'opens', 'alias', 'actions'),
          ...(ids.has(`app:${a.name}`)
            ? only(
                a,
                ...['available', 'newest', 'no_build', 'release_pages', 'platform', 'platform_name', 'stale'],
                ...['package', 'packages', 'source', 'index', 'signed'],
              )
            : {}),
          installed: {version: String((a.installed as Row).version ?? ''), from: ''},
          runtimes: (Array.isArray(a.runtimes) ? a.runtimes : []).filter(runtime),
        })),

    /** `session list`: this hub's. */
    sessions: (raw: unknown): Row[] => rowsOf(raw).filter(s => !s.run && inHub(s.project) && app(s.app)), // the host's own runs aside

    /** `station list`: the built-in ones, and those of a package a guest may know. The hub's own .pst files are read apart. */
    stations: (raw: unknown): Row[] =>
      rowsOf(raw)
        .filter(s => s.source === 'builtin' || pkg(s.package))
        .map(s => only(s, 'name', 'description', 'language', 'source', 'package')),

    /** `example list` */
    examples(raw: unknown): Row[] {
      read();
      return rowsOf(raw)
        .filter(e => ids.has(`example:${e.id}`))
        .map(e => only(e, 'id', 'name', 'app', 'kind', 'description', 'source', 'package', 'version'));
    },

    /** `runtime list`: of several versions the newest, the one the list speaks of. */
    runtimes(raw: unknown): Row {
      read();
      const catalog = isRow(raw) ? raw : {};
      const newest = new Map<string, Row>();
      for (const r of rowsOf(catalog.runtimes).filter(r => runtime(r.name))) {
        const other = newest.get(String(r.name));
        if (!other || String(r.version).localeCompare(String(other.version), 'en', {numeric: true}) > 0) newest.set(String(r.name), r);
      }
      return {
        runtimes: [...newest.values()].map(r =>
          only(
            r,
            ...['id', 'name', 'label', 'description', 'alias', 'version', 'protocol', 'modes', 'granularities', 'transports'],
            ...['backends', 'native', 'image', 'pinned', 'limits', 'packages'],
          ),
        ),
        errors: [], // they name the files of the host's own runtimes
        ...only(catalog, 'order'),
        backends: rowsOf(catalog.backends).map(b =>
          only(b, 'name', 'available', 'installed', 'listed', 'detail', 'rootless', 'selinux', 'vm', 'arch'),
        ),
      };
    },

    /** `runtime ps`: what runs in this hub. */
    instances(raw: unknown): Row[] {
      read();
      return rowsOf(raw)
        .filter(l => inHub(l.project) && runtime(l.runtime))
        .map(l => {
          const owner = String(l.owner ?? '').split(':')[0]; // `malachite:…`, or `cli`
          return {
            ...only(l, 'id', 'runtime', 'mode', 'backend', 'state', 'readonly', 'isolation', 'weakened', 'emulated', 'uptime_s', 'idle_s'),
            owner: owner === 'cli' || app(owner) ? owner : '',
            project: '.',
            error: '',
          };
        });
    },

    /** `package status`: no loose app package, each of which the host added by hand. */
    packages(raw: unknown): Row {
      read();
      const status = isRow(raw) ? raw : {};
      return {
        packages: rowsOf(status.packages)
          .filter(p => pkg(p.name))
          .map(p => ({
            ...only(
              p,
              ...['name', 'version', 'source', 'commit', 'installed', 'dependencies'],
              ...['label', 'description', 'license', 'publisher', 'yours'],
            ),
            icon: null,
            hub: isRow(p.hub) ? only(p.hub, 'id', 'name') : null,
            addons: rowsOf(p.addons).map(addon),
            pinned_by: isRow(p.pinned_by) && app(p.pinned_by.app) ? only(p.pinned_by, 'app', 'label', 'version') : null,
            used_by: rowsOf(p.used_by)
              .filter(u => app(u.app))
              .map(u => only(u, 'app', 'label')),
          })),
        loose: [],
        waiting: rowsOf(status.waiting)
          .filter(a => Array.isArray(a.owners) && a.owners.some(pkg))
          .map(addon),
        kinds: rowsOf(status.kinds)
          .filter(k => taker(k.by))
          .map(k => only(k, 'kind', 'by', 'label', 'version')),
      };
    },

    /**
     * `package check` of the hub: whether each package its hub.toml asks for is here, by the name it says there, the host's own
     * too. Not where that one is from, nor what else could bring it.
     */
    checks: (raw: unknown): Row[] =>
      rowsOf(raw).map(n => ({...only(n, 'kind', 'name', 'range', 'state', 'have'), ...(inHub(n.path) ? only(n, 'path') : {})})),

    /** `about`: the versions of Paperboat and of the apps. */
    about(raw: unknown): Row {
      const about = isRow(raw) ? raw : {};
      const apps = rowsOf(about.apps).filter(a => app(a.name));
      return {...only(about, 'paperboat', 'release_page'), apps: apps.map(a => only(a, 'name', 'version'))};
    },
  };
}
