// What keeps a second share from a hub's people: a socket in their folder itself, `<home>/shared/<hub id>/`, which every
// process with that home finds, whatever its runtime folder is, and which is let go with its process, however that ends.
import {createHash} from 'node:crypto';
import {lstatSync, mkdtempSync, readdirSync, realpathSync, rmdirSync, rmSync, symlinkSync} from 'node:fs';
import {basename, join} from 'node:path';
import {openDoor} from '@paperboatlab/collab/share';

/**
 * To be asked before `openDoor`: that one goes round for ever, and the whole process stands, when the name it takes next
 * is held by something that is no socket of this user's.
 */
export function checkDoor(runtimeDir: string, root: string) {
  const folder = join(runtimeDir, 'shares');
  // the sockets of `root`, as paperboat-collab names them
  const name = createHash('sha256').update(realpathSync(root)).digest('hex').slice(0, 16) + '-';
  let files: string[];
  try {
    files = readdirSync(folder);
  } catch {
    return; // openDoor makes the folder, or says why not
  }
  for (const file of files.filter(file => file.startsWith(name) && file.endsWith('.sock'))) {
    const at = join(folder, file);
    const found = lstatSync(at, {throwIfNoEntry: false});
    if (found && !(found.isSocket() && found.uid === process.geteuid?.() && !(found.mode & 0o077)))
      throw Error(`${at} is in the way: it is not a share's socket. Remove it.`);
  }
}

/**
 * Holds `folder`, the people's of the hub `hub`, for this process; throws `SharedAlready` while another one does. `close`
 * lets go of it.
 */
export async function hold(hub: string, folder: string) {
  checkDoor(folder, folder);
  // A socket's path has room for about a hundred bytes and a home may be longer: the folder is reached by a short link.
  const short = mkdtempSync('/tmp/pb-lock-');
  const link = join(short, 'k');
  try {
    symlinkSync(folder, link);
    const door = await openDoor({runtimeDir: link, hub, root: folder}).catch((error: Error) => {
      // what it says names the folder, not the short way to it, which is gone by then
      error.message = error.message.replaceAll(link, folder);
      throw error;
    });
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
