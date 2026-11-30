// A test's PAPERBOAT_HOME: a fresh folder, by its real path, short enough for the runtimes' sockets.
// macOS: tmpdir() is /var/folders/…/T/, long enough that a kernel's <home>/state/leases/<id>/ipc/runtime.sock
// passes sun_path's 104 bytes (python: "AF_UNIX path too long"), so /tmp there; and /tmp and /var are links to
// /private/…, which paperboatd shows resolved, so the tests expect paths as it shows them.
import {mkdirSync, mkdtempSync, realpathSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';

export const tempHome = (prefix: string) => {
  const home = realpathSync(mkdtempSync(join(process.platform === 'darwin' ? '/tmp' : tmpdir(), prefix)));
  // a runtime of the tests' own in <home>/runtimes, so they hold kernels whatever runtimes ship: a native session that sleeps
  mkdirSync(join(home, 'runtimes'));
  writeFileSync(join(home, 'runtimes/demo.runtime.toml'), 'name = "demo"\nversion = "1.0"\nprotocol = "paperboat-runtime/0"\nmodes = ["session", "exec"]\n' +
    '[image]\nref = "example.org/demo:1.0"\ndigest = "sha256:' + '0'.repeat(64) + '"\n[entry]\nsession = ["sleep", "300"]\n' +
    '[native]\nrequires = "sleep"\nentry.session = ["sleep", "300"]\n');
  return home;
};
