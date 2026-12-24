// What a guest of a shared hub is told of the computer that shares it: the one place that decides it.
import {realpathSync} from 'node:fs';

/** A row of the list as a guest gets it: something this server has, that a search can find. */
export interface GuestRow {
  id: string;
  kind: string;
  label: string;
  description: string;
  alias: string[];
  /** What has to be picked for it. */
  on: string[];
  /** The app it is of or opens in, and the package that brings it; "" when there is none. */
  app: string;
  package: string;
  installed: true;
}

const sameFolder = (a: unknown, b: string | undefined) => {
  try {
    return typeof a === 'string' && !!a && !!b && realpathSync(a) === realpathSync(b);
  } catch {
    return false; // one of them is gone
  }
};

/**
 * What a guest is told of the host's list (`paperboat list --json`). A row is theirs to see when the server has the thing, and it
 * ships with Paperboat, comes from Paperboat's own index, or is one of the shared hub's own packages (in its folder, which the
 * guest sees anyway). What the host installed from a folder, a file, a repository, an index of their own or another hub is left
 * out, and so is a row that doesn't say where it is from. Each row is made field by field, so one the CLI grows later isn't
 * passed on by default.
 */
export function toGuestList(raw: unknown, root?: string): GuestRow[] {
  const text = (v: unknown) => (typeof v === 'string' ? v : '');
  const texts = (v: unknown) => (Array.isArray(v) ? v.filter((x): x is string => typeof x === 'string') : []);
  return (Array.isArray(raw) ? raw : [])
    .filter((r): r is Record<string, unknown> => !!r && typeof r === 'object')
    .filter(r => r.installed === true && (r.from === 'paperboat' || (r.from === 'hub' && sameFolder(r.hub, root))))
    .map(r => ({
      id: text(r.id),
      kind: text(r.kind),
      label: text(r.label),
      description: text(r.description),
      alias: texts(r.alias),
      on: texts(r.on),
      app: text(r.app),
      package: text(r.package),
      installed: true,
    }));
}
