// What the address of a shared hub's Simplicial takes for a station of that hub's list (@paperboat/client). Both ways of
// opening one from another computer use it: a Launcher's window and the hub's page in a browser.
import type {ScopedStation} from '@paperboat/client/browser';

/** The query that opens `station` there: a .pst file of the hub by its path, the scratchpad by none, being what Simplicial
 *  opens by itself. Undefined for a station that has no address there, such as a package's on the server: a shared hub
 *  starts its own .pst files. */
export function stationQuery(station: ScopedStation): string | undefined {
  if (station.relPath) return `?open=${encodeURIComponent(station.relPath)}`;
  return station.path === 'builtin:scratchpad' ? '' : undefined;
}
