// A hub made on this computer for the host of a hub that is shared from it: the folder ~/Hubs/<name>, made a hub by
// `paperboat hub new` as `paperboat share` makes one, and taken away again when it can't be shared. What is there already
// is never touched, hub or not: a name from the network reaches no folder but a new one.
import {execFile} from 'node:child_process';
import {mkdir, rm, rmdir} from 'node:fs/promises';
import {homedir} from 'node:os';
import {join} from 'node:path';
import {promisify} from 'node:util';

const run = promisify(execFile);

/** Why there is no new hub: what the gateway answers with, and a sentence for the person. */
export class NotMade extends Error {
  readonly status: 400 | 409;
  constructor(status: 400 | 409, message: string) {
    super(message);
    this.status = status;
  }
}

/**
 * `typed` as the name of a new hub: what `paperboat hub new` takes for one, and since it comes over the network and names
 * a folder, no control character, no leading dash (the command would read an option) and no very long name.
 */
export function hubName(typed: string) {
  const name = typed.trim();
  // \p{Cs}: half a character, which a file name can't hold
  if (!name || name === '.' || name === '..' || /^-|[/\\"\p{Cc}\p{Cs}]/u.test(name) || Buffer.byteLength(name) > 100)
    throw new NotMade(400, 'That can’t be a hub’s name. Leave out / \\ and quotes, don’t start it with a dash, and keep it short.');
  return name;
}

/** Makes the hub `name` in ~/Hubs: its folder, and `takeBack`, which removes what this made. */
export async function newHub(name: string) {
  const paperboat = process.env.PAPERBOAT_BIN ?? 'paperboat';
  const hubs = join(homedir(), 'Hubs');
  const folder = join(hubs, name);
  const madeHubs = await mkdir(hubs, {recursive: true});
  // made here and nowhere else, so that what is there already is refused in the same step
  await mkdir(folder).catch((error: NodeJS.ErrnoException) => {
    if (error.code === 'EEXIST')
      throw new NotMade(409, 'There is already something at ~/Hubs/' + name + ' on the server. Pick another name.');
    throw error;
  });
  /** Off the list of hubs again, without its .paperboat; a folder that something was written into stays. */
  async function takeBack() {
    await run(paperboat, ['hub', 'remove', folder, '--json']).catch(() => {}); // it never reached the list
    await rm(join(folder, '.paperboat'), {recursive: true, force: true});
    await rmdir(folder).catch(() => {});
    if (madeHubs) await rmdir(hubs).catch(() => {});
  }
  try {
    await run(paperboat, ['hub', 'new', name, '--in', folder, '--json']);
  } catch (error) {
    await takeBack();
    throw error;
  }
  return {folder, takeBack};
}
