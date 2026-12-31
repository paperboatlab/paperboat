// A test's PAPERBOAT_HOME: a fresh folder, by its real path, short enough for the runtimes' sockets.
// macOS: tmpdir() is /var/folders/…/T/, long enough that a kernel's <home>/state/leases/<id>/ipc/runtime.sock
// passes sun_path's 104 bytes (python: "AF_UNIX path too long"), so /tmp there; and /tmp and /var are links to
// /private/…, which paperboatd shows resolved, so the tests expect paths as it shows them.
import '../../../scripts/own-folders.mts';
import type {ElectronApplication} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {mkdirSync, mkdtempSync, realpathSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';

export const tempHome = (prefix: string) => {
  const home = realpathSync(mkdtempSync(join(process.platform === 'darwin' ? '/tmp' : tmpdir(), prefix)));
  // a runtime of the tests' own in <home>/runtimes, so they hold kernels whatever runtimes ship: a native session that sleeps
  mkdirSync(join(home, 'runtimes'));
  writeFileSync(
    join(home, 'runtimes/demo.runtime.toml'),
    'name = "demo"\nversion = "1.0"\nprotocol = "paperboat-runtime/0"\nmodes = ["session", "exec"]\n' +
      '[image]\nref = "example.org/demo:1.0"\ndigest = "sha256:' +
      '0'.repeat(64) +
      '"\n[entry]\nsession = ["sleep", "300"]\n' +
      '[native]\nrequires = "sleep"\nentry.session = ["sleep", "300"]\n',
  );
  // and no index: the list Paperboat ships names its live one, which the Launcher would fetch, and which changes. A spec
  // puts its own lists in <home>/data
  mkdirSync(join(home, 'data'));
  writeFileSync(join(home, 'data/indexes.toml'), '');
  process.env.PAPERBOAT_DATA_DIR = join(home, 'data');
  return home;
};

// Removes a test's home. A process the Launcher started can still be writing in it as it ends (on macOS a goto.spec
// teardown failed with ENOTEMPTY, #543), so the removal retries, as Node's rmSync does for ENOTEMPTY and EBUSY.
export const removeHome = (home: string) => rmSync(home, {recursive: true, force: true, maxRetries: 10, retryDelay: 200});

// Ends a Launcher a test started, and whatever it started that kept its pipes: Playwright counts the app closed, and
// the worker's teardown waits, until its stdout, stderr and Playwright's own pipes close, so a program the Launcher
// left running with them (a browser shell.openExternal's xdg-open started, a paperboatd its CLI started) held the
// teardown five minutes (pb#289). Playwright starts Electron detached: what it started is in its session (its
// process group on macOS) unless it left it, and is stopped there by PID; then this end of its pipes is closed, so one
// that left the session can't hold the worker either.
export async function closeLauncher(app: ElectronApplication | undefined) {
  let proc: ReturnType<ElectronApplication['process']>;
  try {
    proc = app!.process();
  } catch {
    return; // none, or closed already
  }
  const leader = proc.pid!;
  const closed = app!.close().then(
    () => true,
    () => true,
  );
  const within = () => Promise.race([closed, new Promise<boolean>(r => setTimeout(() => r(false), 15_000))]);
  if (await within()) return;
  const left = execFileSync('ps', ['-A', '-o', `pid=,${process.platform === 'linux' ? 'sess' : 'pgid'}=,args=`])
    .toString()
    .split('\n')
    .map(l => l.trim().split(/\s+/))
    .filter(([pid, group]) => Number(group) === leader && Number(pid) !== process.pid);
  for (const [pid, , ...args] of left) {
    console.log(`closeLauncher: ${pid} (${args.join(' ').slice(0, 120)}) outlived the Launcher ${leader}: stopped`);
    try {
      process.kill(Number(pid), 'SIGKILL');
    } catch {}
  }
  for (const s of proc.stdio.slice(1)) s?.destroy(); // stdout, stderr and Playwright's pipes: Node closes the app on all
  if (!(await within())) throw new Error(`the Launcher ${leader} never closed`);
}
