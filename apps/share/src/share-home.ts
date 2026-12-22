// A share's own folder in Paperboat's cache. The station processes of a shared hub keep their runs there, apart from
// the host's own: a guest saves only from it, and the number of runs kept is counted in it. It is named after the
// gateway's process, so the next share removes what a crash left.
import {mkdir, mkdtemp, readdir, rm} from 'node:fs/promises';
import {join} from 'node:path';

function running(pid: number) {
  try {
    process.kill(pid, 0);
    return true;
  } catch (error) {
    return (error as NodeJS.ErrnoException).code !== 'ESRCH';
  }
}

export async function makeShareHome(paperboatHome: string) {
  const shares = join(paperboatHome, 'cache', 'shares');
  await mkdir(shares, {recursive: true});
  for (const name of await readdir(shares)) {
    const pid = Number(/^(\d+)-/.exec(name)?.[1]);
    if (pid && !running(pid)) await rm(join(shares, name), {recursive: true, force: true});
  }
  return mkdtemp(join(shares, process.pid + '-'));
}
