// Installs what a user installs, into a run of its own (README.md): paperboat from the release's rpms, each app with
// `paperboat app install <app>@<version>` from its tarball, through a GitHub of files ($PAPERBOAT_GITHUB_API), so a
// release not yet published installs the same way. Then a fresh paperboatd on its own socket, podman with its own
// store. Nothing here touches the user's own home, daemon, containers or apps.
import {execFileSync, spawn} from 'node:child_process';
import {chmodSync, existsSync, openSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {join} from 'node:path';
import {linuxArchive} from './archives.ts';
import {APPS, bin, deps, dist, env, examples, prefix, root, runtimeDir, sh} from './lib.ts';
import {claim, ours, release} from './owned.ts';

// a folder as it is (git's read-only packs too) in place of `to`
// a folder's content as it is (git's read-only packs too) into `to`, which exists
const copyInto = (from: string, to: string) => execFileSync('cp', ['-a', `${from}/.`, to]);

/** Ends everything a run started, and nothing else: its paperboatd (by its own socket), its containers (in its own
 *  store), its processes (an app server, a station, the Launcher: they carry the run's PAPERBOAT_HOME), podman's
 *  pause process (in the run's XDG_RUNTIME_DIR), and the station files its processes left in /tmp/paperboat-runtime.
 *  Only for a run's own folder (owned.ts): with anything else it does nothing. */
export function endRun() {
  if (!ours(root)) return;
  if (existsSync(bin) && existsSync(join(env.PAPERBOAT_RUNTIME_DIR, 'control.sock')))
    try {
      execFileSync(bin, ['daemon', 'stop'], {env, timeout: 30_000, stdio: 'ignore'});
    } catch {}
  // its containers, in its own store; a run that ended without this leaves records podman can't rejoin ("unable to
  // create a new pause process"): migrate drops that state, then they go
  if (!existsSync(runtimeDir)) claim(runtimeDir, 'runtime dir'); // podman needs its runtime dir to be there
  const rmAll = () => execFileSync('podman', ['rm', '--all', '--force', '--time', '0'], {env, timeout: 60_000, stdio: 'ignore'});
  try {
    rmAll();
  } catch {
    try {
      execFileSync('podman', ['system', 'migrate'], {env, timeout: 60_000, stdio: 'ignore'});
      rmAll();
    } catch {}
  }
  const mine: number[] = [];
  for (const p of readdirSync('/proc')
    .filter(d => /^\d+$/.test(d))
    .map(Number)) {
    if (p === process.pid) continue;
    // what the run started has its environment (an editor or `less` on one of its files doesn't)
    try {
      if (readFileSync(`/proc/${p}/environ`, 'utf8').split('\0').includes(`PAPERBOAT_HOME=${env.PAPERBOAT_HOME}`)) mine.push(p);
    } catch {}
  }
  const pause = join(env.XDG_RUNTIME_DIR, 'libpod/tmp/pause.pid');
  if (existsSync(pause)) mine.push(Number(readFileSync(pause, 'utf8')));
  for (const p of mine)
    try {
      process.kill(p, 'SIGKILL');
    } catch {}
  release(runtimeDir, 'runtime dir'); // its pause process gone, nothing in it is mounted any more
  const records = '/tmp/paperboat-runtime';
  for (const f of existsSync(records) ? readdirSync(records) : []) {
    try {
      if (mine.includes(JSON.parse(readFileSync(join(records, f), 'utf8')).pid)) rmSync(join(records, f));
    } catch {}
  }
}

export default async function setup() {
  if (!existsSync(join(examples, 'hubs/my-hub')))
    throw new Error(`no paperboat-examples checkout at ${examples}: clone it there, or set JOURNEYS_EXAMPLES to one (README.md)`);
  // JOURNEYS_REUSE=1: the last run's install as it is (writing a journey); its paperboatd starts on demand
  if (process.env.JOURNEYS_REUSE && existsSync(join(root, 'apps.json'))) {
    if (!existsSync(runtimeDir)) claim(runtimeDir, 'runtime dir'); // released by the last run's end: podman needs it, marked
    return;
  }
  endRun(); // the last run's, if it didn't end
  // its podman store holds files under sub-uids (the images' layers): removed in its own user namespace, with the
  // run's own storage.conf and runtime dir, then that namespace's pause process ends too
  if (ours(root) && existsSync(join(root, 'storage'))) {
    if (!existsSync(runtimeDir)) claim(runtimeDir, 'runtime dir');
    try {
      execFileSync('podman', ['unshare', 'rm', '-rf', join(root, 'storage')], {env, stdio: 'ignore', timeout: 300_000});
    } catch {}
    endRun();
  }
  claim(root, 'JOURNEYS_ROOT'); // a new folder, or the last run's own: nothing else is wiped
  claim(runtimeDir, 'runtime dir');
  for (const d of ['bin', 'home', 'run', 'xdg/data', 'xdg/config/containers', 'github', 'work', 'stub', 'root-bin'])
    mkdirSync(join(root, d), {recursive: true});
  const files = readdirSync(dist);
  const rpms = files.filter(f => /^paperboat-(cli|devel|launcher)-.*\.rpm$/.test(f));
  if (!rpms.some(f => f.startsWith('paperboat-cli-')) || !rpms.some(f => f.startsWith('paperboat-launcher-')))
    throw new Error(`${dist} has no paperboat-cli and paperboat-launcher rpm (fetch.sh fetches the newest betas)`);
  mkdirSync(prefix, {recursive: true});
  const sudo = prefix === '/' ? 'sudo ' : '';
  for (const f of rpms) execFileSync('sh', ['-c', `rpm2cpio "${join(dist, f)}" | ${sudo}cpio -idmu --quiet`], {cwd: prefix});

  // xdg-open: a page sent to the browser is recorded, never opened; the installer Update now runs too. Before
  // paperboat#140 that is `pkexec dnf install -y <paths>`, recorded; since, `pkexec /bin/sh -c <script> sh dnf <file>
  // <sha256>…`, whose script copies each package into its own folder, checks it and installs the copies: run as it is
  // (as the user), with a dnf and apt-get of root-bin that record what they get and that each is there
  const installerLog = join(root, 'installer.log');
  writeFileSync(join(root, 'bin', 'xdg-open'), `#!/bin/sh\necho "$@" >> "${join(root, 'browser.log')}"\n`);
  writeFileSync(
    join(root, 'bin', 'installer'),
    `#!/bin/sh\nif [ "$2" = /bin/sh ]; then shift; PATH="${join(root, 'root-bin')}:$PATH" exec "$@"; fi\necho "$@" >> "${installerLog}"\n`,
  );
  for (const m of ['dnf', 'apt-get'])
    writeFileSync(
      join(root, 'root-bin', m),
      `#!/bin/sh\nfor f; do case $f in /*) [ -f "$f" ] || { echo "no $f" >&2; exit 1; } ;; esac; done\necho "${m} $*" >> "${installerLog}"\n`,
    );
  for (const f of ['bin/xdg-open', 'bin/installer', 'root-bin/dnf', 'root-bin/apt-get']) chmodSync(join(root, f), 0o755);

  // GitHub as files: each app's release from its tarball; paperboat's a 99.0.0 of stubs, for Check for updates
  const release = (repo: string, tag: string, assets: {name: string; path: string}[]) => {
    mkdirSync(join(root, 'github/repos/paperboatlab', repo), {recursive: true});
    writeFileSync(
      join(root, 'github/repos/paperboatlab', repo, 'releases'),
      JSON.stringify([
        {
          tag_name: tag,
          prerelease: tag.includes('-'),
          html_url: `https://github.com/paperboatlab/${repo}/releases/tag/${tag}`,
          assets: assets.map(a => ({
            name: a.name,
            browser_download_url: `file://${a.path}`,
            size: statSync(a.path).size,
            digest: `sha256:${createHash('sha256').update(readFileSync(a.path)).digest('hex')}`,
          })),
        },
      ]),
    );
  };
  // JOURNEYS_APPS="julix simplicial": only those of the tarballs (a job installs what its journeys use)
  const wanted = (app: string) => !process.env.JOURNEYS_APPS || process.env.JOURNEYS_APPS.split(/[\s,]+/).includes(app);
  const apps: Record<string, string> = {};
  // Linux x86_64's archive of each app (archives.ts), never a Mac's beside it as a second release
  for (const f of files) {
    const a = linuxArchive(f);
    if (a && (APPS as readonly string[]).includes(a.app) && wanted(a.app)) {
      apps[a.app] = a.version;
      release(a.app, `v${a.version}`, [{name: f, path: join(dist, f)}]);
    }
  }
  const stubs = ['paperboat-cli-99.0.0-1.x86_64.rpm', 'paperboat-devel-99.0.0-1.x86_64.rpm', 'paperboat-launcher-99.0.0.x86_64.rpm'];
  for (const s of stubs) writeFileSync(join(root, 'stub', s), s);
  release(
    'paperboat',
    'v99.0.0',
    stubs.map(name => ({name, path: join(root, 'stub', name)})),
  );
  writeFileSync(join(root, 'home/config.toml'), 'channel = "beta"\n');
  if (existsSync(deps) && ours(deps)) {
    mkdirSync(join(root, 'home/state/deps'), {recursive: true});
    copyInto(deps, join(root, 'home/state/deps'));
    writeFileSync(join(root, 'warm'), '');
  }
  // its own XDG_RUNTIME_DIR has no systemd user session: cgroupfs, and files for events and container logs (a lease's
  // log is read through podman: from the journal it would come back empty)
  writeFileSync(
    join(root, 'xdg/config/containers/containers.conf'),
    '[containers]\nlog_driver = "k8s-file"\n[engine]\ncgroup_manager = "cgroupfs"\nevents_logger = "file"\n',
  );
  // podman's store (the runtimes' pinned images, the run's containers) in the run's folder, gone with it: a run that
  // ended badly leaves nothing another run trips on (the images are pulled again, by digest)
  writeFileSync(
    join(root, 'xdg/config/containers/storage.conf'),
    `[storage]\ndriver = "overlay"\ngraphroot = "${join(root, 'storage')}"\nrunroot = "${join(root, 'podman')}"\n`,
  );

  // before anything starts paperboatd: the podman it runs is the run's own store, never the user's
  const graph = execFileSync('podman', ['info', '--format', '{{.Store.GraphRoot}}'], {env, encoding: 'utf8', timeout: 60_000}).trim();
  if (graph !== join(root, 'storage')) throw new Error(`refusing: podman's store is ${graph}, not the run's ${join(root, 'storage')}`);
  // a fresh paperboatd on this run's socket, then the apps (each pulls its runtimes' pinned images)
  console.log(sh(['--version']).trim(), '·', JSON.stringify(apps));
  sh(['runtime', 'list']);
  if (!existsSync(join(root, 'run/control.sock'))) throw new Error('paperboatd did not start on its own socket');
  // paperboat's shipped indexes.toml points at the live paperboat-index, which lists published apps too
  // (paperboat-index#33). Override it only for these installs so each app comes from JOURNEYS_DIST instead of the
  // index (and versions not yet published don't fail), while Launcher journeys still read the configured index.
  const noIndexes = join(root, 'no-indexes');
  mkdirSync(noIndexes, {recursive: true});
  writeFileSync(join(noIndexes, 'indexes.toml'), '');
  for (const [app, v] of Object.entries(apps))
    console.log(sh(['app', 'install', `${app}@${v}`], 1_800_000, {PAPERBOAT_DATA_DIR: noIndexes}).trim());
  // paperboatd's events for the run's report (leases, pulls, exits): what a failure's logs alone don't say
  const events = spawn(bin, ['runtime', 'events', '--json'], {
    env,
    stdio: ['ignore', openSync(join(root, 'run/events.log'), 'w'), 'ignore'],
    detached: true,
  });
  events.unref();
  writeFileSync(join(root, 'apps.json'), JSON.stringify(apps));
  return async () => {
    try {
      process.kill(-events.pid!);
    } catch {}
    for (const app of Object.keys(apps))
      try {
        sh(['app', 'stop', app]);
      } catch {}
    endRun();
    if (existsSync(join(root, 'home/state/deps'))) copyInto(join(root, 'home/state/deps'), claim(deps, 'JOURNEYS_DEPS'));
  };
}
