// What runs, as the journeys look at it: paperboatd's list, and the processes of this run that a session started.
import {readdirSync, readFileSync} from 'node:fs';
import net from 'node:net';
import {join} from 'node:path';
import {env} from './lib.ts';

export type Entry = {port: number; pid: number; app?: string; name?: string; state?: string; windows?: number; dir?: string};

/** paperboatd's list, as the Launcher reads it. */
export function list(op: 'session.list' | 'station.list') {
  return new Promise<Entry[]>((done, no) => {
    const socket = net.connect(join(env.PAPERBOAT_RUNTIME_DIR, 'control.sock'));
    let said = '';
    socket.on('error', no);
    socket.on('connect', () => socket.write(`${JSON.stringify({id: 1, op, args: {}})}\n`));
    socket.on('data', d => {
      said += d;
      for (const line of said.split('\n').slice(0, -1)) {
        const answer = JSON.parse(line);
        if (answer.id !== 1) continue;
        socket.destroy();
        if (answer.ok) done(answer.result);
        else no(new Error(`${op}: ${answer.error}`));
      }
    });
  });
}

export const running = async () => (await list('station.list')).filter(s => s.state === 'running');

/** Whether `pid` still runs (a process that has ended and is not yet reaped does not). */
export function alive(pid: number) {
  try {
    return !/^State:\s+Z/m.test(readFileSync(`/proc/${pid}/status`, 'utf8'));
  } catch {
    return false;
  }
}

/** The processes of this run that a session started: each carries the mark of one. */
export function marked() {
  const mark = `PAPERBOAT_OWNED=${env.PAPERBOAT_RUNTIME_DIR}`;
  return readdirSync('/proc')
    .filter(p => /^\d+$/.test(p))
    .map(Number)
    .filter(pid => {
      try {
        return readFileSync(`/proc/${pid}/environ`, 'utf8').split('\0').includes(mark) && alive(pid);
      } catch {
        return false;
      }
    });
}

/** Every process on the list and every one a session started, to see them all gone later. */
async function processes() {
  const listed = [...(await list('session.list')), ...(await list('station.list'))].map(e => e.pid);
  return [...new Set([...listed, ...marked()])];
}

/** What runs and goes on running: not a command that is over in a moment. */
export async function steady() {
  const first = await processes();
  await new Promise(done => setTimeout(done, 5_000));
  return (await processes()).filter(pid => first.includes(pid));
}

/** Past the time a session is given after its last window has gone. */
export const grace = () => new Promise(done => setTimeout(done, 25_000));
