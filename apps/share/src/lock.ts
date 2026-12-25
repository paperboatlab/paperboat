// What keeps a second share from a hub's people: a socket in their folder itself, `<home>/shared/<hub id>/`, which every
// process with that home finds, whatever its runtime folder is, and which is let go with its process, however that ends.
import {mkdtempSync, rmdirSync, rmSync, symlinkSync} from 'node:fs';
import {basename, join} from 'node:path';
import {openDoor} from '@paperboatlab/collab/share';

/**
 * Holds `folder`, the people's of the hub `hub`, for this process; throws `SharedAlready` while another one does. `close`
 * lets go of it.
 */
export async function hold(hub: string, folder: string) {
  // A socket's path has room for about a hundred bytes and a home may be longer: the folder is reached by a short link.
  const short = mkdtempSync('/tmp/pb-lock-');
  const link = join(short, 'k');
  try {
    symlinkSync(folder, link);
    const door = await openDoor({runtimeDir: link, hub, root: folder});
    return {
      close() {
        door.close();
        // by then the link is gone, and `close` found nothing to take away
        rmSync(join(folder, 'shares', basename(door.socket)), {force: true});
      },
    };
  } finally {
    rmSync(link, {force: true}); // the link itself, never what it leads to
    rmdirSync(short);
  }
}
