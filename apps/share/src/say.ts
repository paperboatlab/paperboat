// What Paperboat itself says. The apps of a shared hub print lines of their own, and some run inside this process. In a
// terminal `paperboat share` therefore starts it with stdout and stderr in a log (PAPERBOAT_SHARE_LOG) and keeps the
// terminal on two other descriptors (PAPERBOAT_SHARE_SAY), for these words alone. The computer's service has neither: its
// stdout and stderr are its log.
import {writeSync} from 'node:fs';
import {isatty} from 'node:tty';
import {format} from 'node:util';

const apart = process.env.PAPERBOAT_SHARE_SAY?.split(',').map(Number);
export const appsLog = process.env.PAPERBOAT_SHARE_LOG;
delete process.env.PAPERBOAT_SHARE_SAY; // this process's alone, not for what it starts
delete process.env.PAPERBOAT_SHARE_LOG;

function write(fd: number, words: unknown[]) {
  try {
    writeSync(fd, format(...words) + '\n');
  } catch {} // the terminal is gone: the share goes on
}

export const say = {
  log: (...words: unknown[]) => (apart ? write(apart[0], words) : console.log(...words)),
  error: (...words: unknown[]) => (apart ? write(apart[1], words) : console.error(...words)),
  /** `log` is read by a person. */
  terminal: apart ? isatty(apart[0]) : !!process.stdout.isTTY,
};
