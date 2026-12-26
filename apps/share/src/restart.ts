// What the share needs to start an app's server again: to see that the old one has ended, and that the new one answers.
import type {ChildProcess} from 'node:child_process';
import {once} from 'node:events';
import {setTimeout as delay} from 'node:timers/promises';
import {GRACE} from './keeper.ts';

/** The longest a server is waited for. */
const SLOW = 60_000;
const gone = (child: ChildProcess) => child.exitCode !== null || child.signalCode !== null;

/**
 * Waits until the server on `port` refuses a request from nobody, as an app that supports shared sign-in does. True: its
 * answer also says that it decides by each person's right. A slow start is not a failed one: the server is waited for as
 * long as `child`, its process, lives, a minute at most.
 */
export async function answered(port: number, child: ChildProcess) {
  for (const late = Date.now() + SLOW; ; ) {
    const reply = await fetch('http://127.0.0.1:' + port + '/', {redirect: 'manual', signal: AbortSignal.timeout(1000)}).catch(() => null);
    if (reply?.status === 403) return reply.headers.get('x-paperboat-rights') === '1';
    if (reply) throw Error('Both installed apps must support shared hub sign-in.');
    if (gone(child)) throw Error('its server ended');
    if (Date.now() >= late) throw Error('its server did not answer within a minute');
    await delay(100);
  }
}

/** Ends a process and waits until it is gone; one that is still there after GRACE is killed. */
export async function ended(child: ChildProcess) {
  if (gone(child)) return;
  const exited = once(child, 'exit');
  child.kill();
  const late = setTimeout(() => child.kill('SIGKILL'), GRACE);
  await exited;
  clearTimeout(late);
}
