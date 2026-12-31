// The address of the hubs the service shares: a Tailscale of Paperboat's own, beside the computer's own where there is
// one. `tailscaled` runs as this user, in userspace networking, which hands whatever reaches the node on a port without
// Serve to 127.0.0.1 of where it runs. So it runs in a network of its own (pasta, forwarding nothing either way), which
// is shown to reach nothing of this computer's before it starts (apart.ts), and Serve and Funnel reach Paperboat over a
// socket. Its state is in <Paperboat home>/shared/tailscale, with its log beside it.
import {execFile, spawn, type ChildProcess} from 'node:child_process';
import {once} from 'node:events';
import {
  accessSync,
  appendFileSync,
  chmodSync,
  closeSync,
  constants,
  fstatSync,
  mkdirSync,
  openSync,
  readFileSync,
  readSync,
  rmSync,
  statSync,
  truncateSync,
  writeFileSync,
} from 'node:fs';
import {delimiter, join} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {ask, bait} from './apart.ts';
import {keep} from './keeper.ts';
import {say} from './say.ts';
import {opens, type Open} from './shared.ts';

/** Root of the computer itself, not of a container's user namespace: user 0 where user ids are the system's own. There
 *  pasta changes to the user nobody, so it can't hand this service a network of its own; it goes by the same test. */
export function rootOfTheComputer() {
  if (process.geteuid?.() !== 0) return false;
  try {
    return /^\s*0\s+0\s+4294967295\s*$/.test(readFileSync('/proc/self/uid_map', 'utf8'));
  } catch {
    return false;
  }
}
const notAsRoot = 'As root, Paperboat can’t give a hub an address yet. Start it as an ordinary user.';

/** Where setting the address up stands: what is waited for, with the page that the person has to open for it. */
export type Step =
  | {state: 'starting'}
  | {state: 'signin' | 'approve'; url: string}
  | {state: 'allow'; url: string; account: string}
  | {state: 'ready'; address: string; account: string};

type Status = {
  Version?: string;
  BackendState?: string;
  AuthURL?: string;
  Self?: {DNSName?: string; UserID?: number};
  User?: Record<string, {LoginName?: string}>;
};
type Served = {Web?: Record<string, {Handlers?: Record<string, {Proxy?: string}>}>; AllowFunnel?: Record<string, boolean>};
/** A `tailscale` command that may wait for the person: what it has printed, and how it ended. */
type Waiting = {child: ChildProcess; said: string; code?: number | null};

// Funnel takes 443, 8443 and 10000 only
const ports = [443, 8443] as const;
const link = /https:\/\/login\.tailscale\.com\/[^\s"]+/;
// an address of the isolated network's own, where pasta answers for the computer's resolver
const resolver = '169.254.1.53';
/** How long tailscaled has to answer once it is started. */
const slow = 30_000;
/** What tailscaled's log may grow to; its last half is what stays then. */
const logSize = 1024 * 1024;
// What tailscaled is started by: its own resolv.conf, then the proof that this network is apart, then tailscaled. It is
// `unshare` that pasta runs, whose children SELinux and AppArmor leave as they would be outside. pasta gives them nowhere
// to write to, so what they say goes to the log, at its end: it may be cut while they write.
const within = 'exec >>"$1" 2>&1 && mount --bind "$2" /etc/resolv.conf && "$3" -e "$4" "$5" "$6" && shift 6 && exec "$@"';
const notApart =
  'pasta, which keeps Paperboat’s Tailscale apart from the rest of this computer, isn’t installed or can’t do that here. ' +
  'Install the package passt, or update it.';

/** The node's name in the network, after a hub's: what a name in DNS takes. */
export const nodeName = (hub: string) =>
  hub
    .normalize('NFKD')
    .replace(/\p{M}/gu, '')
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '-')
    .replace(/^-+/, '')
    .slice(0, 63)
    .replace(/-+$/, '') || 'paperboat';

/** The last `size` bytes of `file`: nothing of one that can't be read. */
function tail(file: string, size: number) {
  try {
    const fd = openSync(file, 'r');
    try {
      const all = fstatSync(fd).size;
      const last = Buffer.alloc(Math.min(size, all));
      readSync(fd, last, 0, last.length, all - last.length);
      return last;
    } finally {
      closeSync(fd);
    }
  } catch {
    return Buffer.alloc(0);
  }
}

/** Cuts the log to its last part once it is big. */
function cut(file: string) {
  try {
    if (statSync(file).size <= logSize) return;
    const last = tail(file, logSize / 2);
    truncateSync(file);
    appendFileSync(file, last);
  } catch {} // a disk that is full is no reason to end the share
}

/** Why tailscaled ended, from what it said: its last line that names a fault, else its last one. */
function reason(said: string) {
  const lines = said
    .split('\n')
    .map(line => line.replace(/^\d{4}\/\d\d\/\d\d [\d:.]+ /, '').trim())
    .filter(Boolean);
  const fault = /error|fail|denied|can(no|['’])t|unable|not permitted|no such|refused|invalid/i;
  // a sign-in's page is not to be handed on
  const line = lines.findLast(line => fault.test(line)) ?? lines.at(-1);
  return line?.replace(/https:\/\/login\.tailscale\.com\/[\w/?=&-]+/g, '…').replace(/\.$/, '');
}

export class Tailnet {
  private readonly state: string;
  private readonly socket: string;
  private readonly runtime: string;
  private readonly fault: () => void;
  // the service's own: a share's caller changes PATH, for the apps
  private readonly path = process.env.PATH ?? '';
  private daemon: ChildProcess | undefined;
  private cutting: NodeJS.Timeout | undefined;
  private closing = false;
  private up: Waiting | undefined;
  private readonly setting = new Map<Open, Waiting>();
  // one look at a time: two would start two of everything
  private last: Promise<unknown> = Promise.resolve();

  /** `fault`: tailscaled ended by itself, and the address with it. */
  constructor(home: string, runtime: string, fault: () => void) {
    this.state = join(home, 'shared', 'tailscale');
    this.socket = join(runtime, 'tailscaled.sock');
    this.runtime = runtime;
    this.fault = fault;
  }

  /** The program `name` where PATH or the system's own folders have it: a user's PATH often lacks sbin. */
  private program(name: string) {
    for (const dir of [...this.path.split(delimiter), '/usr/sbin', '/usr/local/sbin', '/usr/bin']) {
      if (!dir) continue;
      try {
        accessSync(join(dir, name), constants.X_OK);
        return join(dir, name);
      } catch {}
    }
  }

  private env() {
    return {...process.env, PATH: this.path};
  }

  /** The ports of the address that each way of sharing has. */
  private kept(): Partial<Record<Open, number>> {
    try {
      const read = JSON.parse(readFileSync(join(this.state, 'ports.json'), 'utf8')) as Partial<Record<Open, number>>;
      return Object.fromEntries(Object.entries(read).filter(([, port]) => (ports as readonly number[]).includes(port)));
    } catch {
      return {};
    }
  }

  private keepPorts(kept: Partial<Record<Open, number>>) {
    writeFileSync(join(this.state, 'ports.json'), JSON.stringify(kept) + '\n', {mode: 0o600});
  }

  /** The port of the address that hubs open to `open` are on: the first kind shared gets 443, and it stays so until
   *  `trade`. */
  private port(open: Open): number {
    const kept = this.kept();
    const has = kept[open];
    if (has) return has;
    const free = ports.find(port => !opens.some(other => other !== open && kept[other] === port)) ?? ports[0];
    this.keepPorts({...kept, [open]: free});
    return free;
  }

  /** What Serve and Funnel hand on now. */
  private async served(): Promise<Served> {
    const {ok, out} = await this.tailscale(['serve', 'status', '--json']);
    try {
      return ok ? (JSON.parse(out || '{}') as Served) : {};
    } catch {
      return {};
    }
  }

  private tailscale(args: string[]) {
    return new Promise<{ok: boolean; out: string}>(resolve =>
      execFile(
        this.program('tailscale') ?? 'tailscale',
        ['--socket=' + this.socket, ...args],
        {timeout: 20_000, env: this.env()},
        (error, stdout) => resolve({ok: !error, out: stdout}),
      ),
    );
  }

  private async status() {
    const {ok, out} = await this.tailscale(['status', '--json']);
    if (!ok) return;
    try {
      return JSON.parse(out) as Status;
    } catch {
      return;
    }
  }

  /** tailscaled, running: started where it isn't. */
  private async start() {
    if (this.closing) throw Error('Paperboat’s share service is ending.');
    if (this.daemon && this.daemon.exitCode === null && this.daemon.signalCode === null) return;
    await this.end(); // nothing of one that ended may hold the state
    if (process.platform !== 'linux') throw Error('Paperboat gives a hub an address on Linux only, for now.');
    if (rootOfTheComputer()) throw Error(notAsRoot);
    const tailscaled = this.program('tailscaled');
    if (!tailscaled || !this.program('tailscale'))
      throw Error('Tailscale isn’t installed on this computer. Install the package tailscale.');
    const pasta = this.program('pasta');
    if (!pasta) throw Error(notApart);
    mkdirSync(this.state, {recursive: true, mode: 0o700});
    const names = join(this.runtime, 'resolv.conf'),
      verdict = join(this.runtime, 'tailnet-apart'),
      log = join(this.state, 'tailscaled.log');
    // it holds the page a sign-in opens, so it is this user's alone
    writeFileSync(log, '', {mode: 0o600});
    chmodSync(log, 0o600);
    writeFileSync(names, 'nameserver ' + resolver + '\n', {mode: 0o600});
    rmSync(this.socket, {force: true});
    rmSync(verdict, {force: true});
    const ours = await bait();
    try {
      const child = spawn(
        pasta,
        [
          ...['--config-net', '--quiet', '--foreground'],
          // nothing of this computer's loopback comes in, and nothing of the network's goes to it
          ...['-t', 'none', '-u', 'none', '-T', 'none', '-U', 'none', '--no-map-gw'],
          ...['--dns-forward', resolver, '--'],
          ...['unshare', '--mount', 'sh', '-c', within, 'paperboat-tailscale'],
          ...[log, names, process.execPath, ask, verdict, ours.ports.join(','), tailscaled],
          '--tun=userspace-networking',
          '--statedir=' + this.state,
          '--socket=' + this.socket,
          '--port=0',
        ],
        // a group of its own: pasta passes no signal on, so ending it takes the group
        {detached: true, stdio: ['ignore', 'ignore', 'pipe'], env: this.env()},
      );
      this.daemon = child;
      this.cutting = setInterval(cut, 1000, log).unref();
      let said = '';
      child.stderr!.on('data', data => (said = (said + data).slice(-2000)));
      child.on('error', error => (said += error.message));
      if (child.pid) keep(child, true);
      for (const late = Date.now() + slow; ; await delay(100)) {
        // whether it has ended first: what it wrote is all there then
        const ended = child.exitCode !== null || child.signalCode !== null || !child.pid;
        let reached: string[] | undefined;
        try {
          reached = (JSON.parse(readFileSync(verdict, 'utf8')) as {reached: string[]}).reached;
        } catch {}
        const apart = reached?.length === 0 && !ours.reached();
        if (apart && (await this.status())) break;
        if (ended || reached?.length || ours.reached() || Date.now() >= late) {
          await this.end();
          if (this.closing) throw Error('Paperboat’s share service is ending.');
          if (!apart) {
            if (said.trim()) say.error('paperboat share: pasta: ' + said.trim());
            throw Error(notApart);
          }
          const why = reason(tail(log, 8000).toString()) ?? reason(said);
          throw Error('Paperboat’s Tailscale didn’t start' + (why ? ': ' + why : '') + '. Its log is ' + log + '.');
        }
      }
      child.once('exit', () => {
        if (this.daemon === child && !this.closing) this.fault();
      });
    } finally {
      ours.close();
    }
    // nothing that was set up before stays on: each hub sets up its own again
    await this.tailscale(['serve', 'reset']);
  }

  private run(args: string[]): Waiting {
    const child = spawn(this.program('tailscale') ?? 'tailscale', ['--socket=' + this.socket, ...args], {
      stdio: ['ignore', 'pipe', 'pipe'],
      env: this.env(),
    });
    const waiting: Waiting = {child, said: ''};
    for (const stream of [child.stdout!, child.stderr!]) stream.on('data', data => (waiting.said = (waiting.said + data).slice(-4000)));
    child.once('error', () => (waiting.code = 1));
    child.once('close', code => (waiting.code = code));
    keep(child);
    return waiting;
  }

  private static failed(what: string, waiting: Waiting) {
    return Error(what + ': ' + (waiting.said.trim().split('\n').at(-1) || 'Tailscale didn’t say why.'));
  }

  /** The name the node signs in under: the one it has, so that the address stays, or one after the hub. */
  private named(hub: string) {
    try {
      return readFileSync(join(this.state, 'name'), 'utf8').trim();
    } catch {
      return nodeName(hub);
    }
  }

  private async signIn(name: string, status: Status): Promise<Step> {
    if (status.BackendState === 'NeedsMachineAuth') return {state: 'approve', url: 'https://login.tailscale.com/admin/machines'};
    if (this.up?.code !== undefined) {
      const done = this.up;
      this.up = undefined;
      if (done.code !== 0) throw Tailnet.failed('The sign-in to Tailscale failed', done);
    }
    this.up ??= this.run(['up', '--hostname=' + this.named(name), '--accept-dns=false']);
    const url = status.AuthURL || link.exec(this.up.said)?.[0];
    return url ? {state: 'signin', url} : {state: 'starting'};
  }

  private async look(open: Open, name: string, target: string): Promise<Step> {
    await this.start();
    const status = await this.status();
    if (!status) return {state: 'starting'};
    const [, major, minor] = /^(\d+)\.(\d+)/.exec(status.Version ?? '') ?? [];
    // a socket as what Serve hands on to came with 1.94
    if (major === '1' && Number(minor) < 94) {
      await this.end(); // so that the newer one is what runs once it is there
      throw Error('Tailscale on this computer is too old: Paperboat needs 1.94 or newer. Update the package tailscale.');
    }
    if (status.BackendState === 'Starting') return {state: 'starting'};
    if (status.BackendState !== 'Running') return this.signIn(name, status);
    this.up = undefined;
    const host = status.Self?.DNSName?.replace(/\.$/, '');
    if (!host) return {state: 'starting'};
    writeFileSync(join(this.state, 'name'), host.split('.')[0] + '\n', {mode: 0o600});
    const port = this.port(open);
    const at = host + ':' + port;
    const served = await this.served();
    const there = served.Web?.[at]?.Handlers?.['/']?.Proxy === 'unix:' + target && !!served.AllowFunnel?.[at] === (open === 'anywhere');
    const account = status.User?.[String(status.Self?.UserID)]?.LoginName ?? '';
    let waiting = this.setting.get(open);
    if (there) {
      this.setting.delete(open);
      return {state: 'ready', address: 'https://' + host + (port === 443 ? '' : ':' + port), account};
    }
    if (waiting?.code !== undefined && waiting.code !== 0) {
      this.setting.delete(open);
      throw Tailnet.failed(
        open === 'anywhere' ? 'Tailscale couldn’t open it to the internet' : 'Tailscale couldn’t share it with your network',
        waiting,
      );
    }
    // Tailscale asks for a page to be opened and waits, or ends having only asked: then it is run again
    if (!waiting || (waiting.code === 0 && !link.test(waiting.said))) {
      // handing on to a socket takes root, or an operator who has sudo: in pasta's namespace this user is uid 0, to
      // tailscaled and from outside alike, so it passes. It would not for a tailscaled that runs outside one.
      waiting = this.run([open === 'anywhere' ? 'funnel' : 'serve', '--bg', '--https=' + port, 'unix:' + target]);
      this.setting.set(open, waiting);
    }
    const url = link.exec(waiting.said)?.[0];
    if (url && waiting.code === 0) this.setting.delete(open);
    return url ? {state: 'allow', url, account} : {state: 'starting'};
  }

  private next<T>(work: () => Promise<T>) {
    const done = this.last.then(work);
    this.last = done.catch(() => {});
    return done;
  }

  /** One step further towards an address for hubs open to `open`, which Tailscale hands to the socket `target`. */
  step(open: Open, name: string, target: string): Promise<Step> {
    return this.next(() => this.look(open, name, target));
  }

  /** No hub is open to `open`: nothing is handed on for it, now or after a yes that comes later. */
  off(open: Open) {
    return this.next(() => this.takeOff(open));
  }

  /** `one` and `other` trade their ports, with nothing handed on for either: what was at one's address is then the
   *  other's to take. */
  trade(one: Open, other: Open) {
    return this.next(async () => {
      await this.takeOff(one);
      await this.takeOff(other);
      const {[one]: first, [other]: second, ...rest} = this.kept();
      // neither kept one: there is nothing to trade, and tailscaled may never have had a folder
      if (first || second) this.keepPorts({...rest, ...(second && {[one]: second}), ...(first && {[other]: first})});
    });
  }

  private async takeOff(open: Open) {
    // the command that waits for the yes would set it up then
    const waiting = this.setting.get(open);
    this.setting.delete(open);
    if (waiting && waiting.code === undefined) {
      waiting.child.kill();
      await once(waiting.child, 'close');
    }
    const port = this.kept()[open];
    if (!this.daemon || !port) return;
    // only where there is something: without Funnel switched on for the network, `funnel off` asks for it and waits
    const {Web, AllowFunnel} = await this.served();
    if (!Object.keys({...Web, ...AllowFunnel}).some(at => at.endsWith(':' + port))) return;
    await this.tailscale([open === 'anywhere' ? 'funnel' : 'serve', '--https=' + port, 'off']);
  }

  /** The whole group: pasta passes no signal on, and tailscaled in it can outlive it. */
  private async end() {
    const group = this.daemon?.pid;
    this.daemon = undefined;
    clearInterval(this.cutting);
    if (!group) return;
    const left = (signal: NodeJS.Signals | 0) => {
      try {
        process.kill(-group, signal);
        return true;
      } catch {
        return false;
      }
    };
    if (!left('SIGTERM')) return;
    for (const late = Date.now() + 4000; left(0); await delay(50))
      if (Date.now() >= late) {
        left('SIGKILL');
        return;
      }
  }

  /** Ends what it started. The node stays signed in: the next start needs no page opened. */
  async close() {
    this.closing = true;
    this.up?.child.kill();
    for (const {child} of this.setting.values()) child.kill();
    await this.end();
  }
}
