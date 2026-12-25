// Where a folder dialog opens when the page names the last one: that folder while it is there. One that is gone, or
// that is no folder or no whole path, starts it where the system does, and nothing tells the page which it was. No
// electron import, so the test reads it.
import {stat} from 'node:fs/promises';
import {isAbsolute} from 'node:path';

export const startFolder = async (at: unknown): Promise<string | undefined> =>
  typeof at === 'string' &&
  isAbsolute(at) &&
  (await stat(at).then(
    s => s.isDirectory(),
    () => false,
  ))
    ? at
    : undefined;
