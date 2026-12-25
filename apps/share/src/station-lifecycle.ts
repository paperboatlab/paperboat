import {createHash, randomBytes} from 'node:crypto';
import {spawn, type ChildProcess} from 'node:child_process';
import {once} from 'node:events';
import {existsSync, realpathSync, statSync} from 'node:fs';
import {mkdtemp, open, readFile, realpath, rm, stat} from 'node:fs/promises';
import {dirname, isAbsolute, join, relative, resolve} from 'node:path';
import {tmpdir} from 'node:os';
import {setTimeout as delay} from 'node:timers/promises';
import {parse} from 'smol-toml';
import {keep} from './keeper.ts';
import {freePorts} from './ports.ts';
import {inspectPst, safeHubPath, snapshotKey, type FileSnapshot} from './pst.ts';
import type {PackageStation, StationMetadata} from './station.ts';

const host = '127.0.0.1';
const maxRunning = 8;
const maxStarts = 2;
const maxStagedPackageBytes = 512n * 1024n * 1024n;
const unpackTimeoutMs = 60_000;
const hostReadyTimeoutMs = 10_000;

type PackageRecord = {
  path: string;
  metadata: StationMetadata;
  snapshot: FileSnapshot;
  lastUsed: number;
  binding?: PackageStation;
  child?: ChildProcess;
  port?: number; // the one its child was given
  reader?: ChildProcess;
  workspace?: string;
  workspaceCleanup?: Promise<void>;
  starting?: Promise<PackageStation>;
  cleanup?: Promise<void>;
  retired: boolean;
};

export class StationStartError extends Error {
  readonly status: number;

  constructor(message: string, status: number) {
    super(message);
    this.status = status;
  }
}

function currentSnapshot(file: string, root: string, snapshot: FileSnapshot) {
  try {
    if (!samePath(realpathSync(file), file)) return false;
    const now = statSync(file, {bigint: true});
    const fromRoot = relative(root, file);
    return (
      now.isFile() &&
      now.dev === snapshot.dev &&
      now.ino === snapshot.ino &&
      now.size === snapshot.size &&
      now.mtimeNs === snapshot.mtimeNs &&
      now.ctimeNs === snapshot.ctimeNs &&
      fromRoot !== '..' &&
      !fromRoot.startsWith('..' + '/') &&
      !fromRoot.startsWith('..' + '\\')
    );
  } catch {
    return false;
  }
}

async function copyVerifiedArchive(source: string, destination: string, expected: FileSnapshot, digest: string) {
  // The installed reader receives a private copy whose size and digest were checked while copying.
  const input = await open(source, 'r');
  let output: Awaited<ReturnType<typeof open>> | undefined;
  try {
    output = await open(destination, 'wx', 0o600);
    const before = await input.stat({bigint: true});
    const beforeSnapshot: FileSnapshot = {
      dev: before.dev,
      ino: before.ino,
      size: before.size,
      mtimeNs: before.mtimeNs,
      ctimeNs: before.ctimeNs,
    };
    if (!before.isFile() || snapshotKey(beforeSnapshot) !== snapshotKey(expected))
      throw new StationStartError('Station package changed after resolution', 409);
    if (before.size > maxStagedPackageBytes) throw new StationStartError('Station package exceeds the shared host size limit', 413);
    const hash = createHash('sha256');
    const buffer = Buffer.allocUnsafe(1024 * 1024);
    let position = 0;
    while (position < Number(before.size)) {
      const {bytesRead} = await input.read(buffer, 0, Math.min(buffer.length, Number(before.size) - position), position);
      if (!bytesRead) throw new StationStartError('Station package changed while staging', 409);
      hash.update(buffer.subarray(0, bytesRead));
      let written = 0;
      while (written < bytesRead) {
        const result = await output.write(buffer, written, bytesRead - written, position + written);
        if (!result.bytesWritten) throw new StationStartError('Station package could not be staged', 503);
        written += result.bytesWritten;
      }
      position += bytesRead;
    }
    const after = await input.stat({bigint: true});
    const afterSnapshot: FileSnapshot = {
      dev: after.dev,
      ino: after.ino,
      size: after.size,
      mtimeNs: after.mtimeNs,
      ctimeNs: after.ctimeNs,
    };
    const pathSnapshotStat = await stat(source, {bigint: true});
    const pathSnapshot: FileSnapshot = {
      dev: pathSnapshotStat.dev,
      ino: pathSnapshotStat.ino,
      size: pathSnapshotStat.size,
      mtimeNs: pathSnapshotStat.mtimeNs,
      ctimeNs: pathSnapshotStat.ctimeNs,
    };
    if (
      snapshotKey(afterSnapshot) !== snapshotKey(expected) ||
      snapshotKey(pathSnapshot) !== snapshotKey(expected) ||
      !samePath(await realpath(source), source) ||
      hash.digest('hex') !== digest
    )
      throw new StationStartError('Station package changed while staging', 409);
    await output.sync();
  } finally {
    await input.close();
    await output?.close();
  }
}

function alive(child: ChildProcess) {
  return child.exitCode === null && child.signalCode === null;
}

async function stopChild(child: ChildProcess) {
  if (!alive(child)) return;
  const exited = once(child, 'exit').then(() => undefined);
  child.kill('SIGTERM');
  const firstWait = await Promise.race([exited.then(() => true), delay(1500).then(() => false)]);
  if (!firstWait && alive(child)) {
    child.kill('SIGKILL');
    await Promise.race([exited, delay(1500)]);
  }
}

// One manager per hub coalesces starts and owns each host and extracted package directory.
export class StationLifecycle {
  private readonly records = new Map<string, PackageRecord>();
  private readonly inspections = new Map<string, ReturnType<typeof inspectPst>>();
  private readonly tempParent: string;
  private workspaceRootPromise?: Promise<string>;
  private closed = false;
  private inFlight = 0;
  private readonly root: string;
  private readonly engine: string;
  private readonly hostProgram: string;
  private readonly appDir: string;
  private readonly shareHome: string;

  constructor(root: string, engine: string, hostProgram: string, appDir: string, shareHome: string) {
    this.root = root;
    this.engine = engine;
    this.hostProgram = hostProgram;
    this.appDir = appDir;
    this.shareHome = shareHome;
    this.tempParent = realpathSync(tmpdir());
  }

  async discover(rows: readonly unknown[]): Promise<Map<string, StationMetadata>> {
    const listed = new Map<string, {name: string; version: string}>();
    if (this.closed) return new Map();
    for (const row of rows) {
      if (!row || typeof row !== 'object' || Array.isArray(row)) continue;
      const file = row as {kind?: unknown; path?: unknown; station?: unknown};
      if (file.kind !== 'file' || typeof file.path !== 'string' || !file.path.toLowerCase().endsWith('.pst')) continue;
      if (!file.station || typeof file.station !== 'object' || Array.isArray(file.station)) continue;
      const station = file.station as {name?: unknown; version?: unknown};
      if (typeof station.name !== 'string' || !station.name || typeof station.version !== 'string') continue;
      listed.set(file.path, {name: station.name, version: station.version});
    }
    for (const path of this.records.keys()) if (!listed.has(path)) this.retire(path);
    const found = new Map<string, StationMetadata>();
    for (const [path, identity] of listed) {
      try {
        safeHubPath(this.root, path);
        const file = await this.inspect(path);
        let record = this.records.get(path);
        if (record && record.metadata.sha256 !== file.sha256) this.retire(path);
        record = this.records.get(path);
        const metadata = {name: identity.name, version: identity.version, sha256: file.sha256};
        if (record) {
          record.metadata = metadata;
          record.snapshot = file.snapshot;
        } else {
          record = {path, metadata, snapshot: file.snapshot, lastUsed: Date.now(), retired: false};
          this.records.set(path, record);
        }
        found.set(path, metadata);
      } catch {
        this.retire(path);
      }
    }
    return found;
  }

  activeStations() {
    return [...this.records.values()].flatMap(record => (record.binding && this.current(record) ? [record.binding] : []));
  }

  touch(station: PackageStation) {
    const record = this.records.get(station.path);
    if (record?.binding === station && this.current(record)) record.lastUsed = Date.now();
  }

  sweep() {
    for (const [path, record] of this.records) {
      if (record.binding && !this.current(record)) this.retire(path);
      else if ((record.starting || record.reader) && !currentSnapshot(safeHubPath(this.root, path), this.root, record.snapshot))
        this.retire(path);
    }
  }

  async start(path: string, expectedDigest: string, occupied: (station: PackageStation) => boolean = () => true): Promise<PackageStation> {
    if (this.closed) throw new StationStartError('Shared station manager is shutting down', 503);
    if (!/^[a-f0-9]{64}$/.test(expectedDigest)) throw new StationStartError('Package identity is missing', 409);
    const record = this.records.get(path);
    if (!record) throw new StationStartError('Station package needs a fresh hub listing', 409);
    let inspected: Awaited<ReturnType<typeof inspectPst>>;
    try {
      inspected = await this.inspect(path);
    } catch {
      this.retire(path);
      throw new StationStartError('Station package is invalid or unavailable', 422);
    }
    if (record.metadata.sha256 !== inspected.sha256 || expectedDigest !== inspected.sha256) {
      this.retire(path);
      throw new StationStartError('Station package changed after resolution', 409);
    }
    record.snapshot = inspected.snapshot;
    if (record?.binding && this.current(record)) {
      record.lastUsed = Date.now();
      return record.binding;
    }
    if (record?.starting) return record.starting;
    if (this.inFlight >= maxStarts) throw new StationStartError('Shared station host capacity is busy', 503);
    if (this.activeStations().length + this.inFlight >= maxRunning && !this.idleRecord(record, occupied))
      throw new StationStartError('All shared station hosts are in use', 503);
    if (!existsSync(this.engine) || !existsSync(this.hostProgram))
      throw new StationStartError('The installed station runtime is unavailable', 503);
    this.inFlight++;
    record.starting = this.launch(record, inspected.file, occupied);
    return record.starting;
  }

  async close() {
    this.closed = true;
    const pending = [...this.records.keys()].map(path => this.retire(path));
    await Promise.all(pending);
    const root = await this.workspaceRootPromise?.catch(() => undefined);
    if (root) await rm(root, {recursive: true, force: true});
  }

  private current(record: PackageRecord) {
    return (
      !record.retired &&
      this.records.get(record.path) === record &&
      !!record.binding &&
      !!record.child &&
      alive(record.child) &&
      currentSnapshot(safeHubPath(this.root, record.path), this.root, record.snapshot)
    );
  }

  private isOccupied(station: PackageStation, occupied: (station: PackageStation) => boolean) {
    try {
      return occupied(station);
    } catch {
      return true;
    }
  }

  private inspect(path: string) {
    let pending = this.inspections.get(path);
    if (!pending) {
      pending = inspectPst(this.root, path);
      this.inspections.set(path, pending);
      const clear = () => {
        if (this.inspections.get(path) === pending) this.inspections.delete(path);
      };
      void pending.then(clear, clear);
    }
    return pending;
  }

  private getWorkspaceRoot() {
    this.workspaceRootPromise ??= mkdtemp(join(this.tempParent, 'paperboat-shared-stations-'));
    return this.workspaceRootPromise;
  }

  private retire(path: string): Promise<void> {
    const record = this.records.get(path);
    if (!record) return Promise.resolve();
    this.records.delete(path);
    record.retired = true;
    if (!record.cleanup) {
      record.cleanup = (async () => {
        const starting = record.starting;
        if (record.reader) await stopChild(record.reader);
        if (record.child) await stopChild(record.child);
        if (starting) await starting.catch(() => undefined);
        if (record.workspaceCleanup) await record.workspaceCleanup;
        if (record.workspace) await rm(record.workspace, {recursive: true, force: true});
        record.child = undefined;
        record.reader = undefined;
        record.workspace = undefined;
        record.binding = undefined;
      })();
    }
    return record.cleanup;
  }

  private async makeRoom(record: PackageRecord, occupied: (station: PackageStation) => boolean) {
    while (this.activeStations().length + this.inFlight > maxRunning) {
      if (record.retired || this.closed) throw new StationStartError('Shared station manager is shutting down', 503);
      const idle = this.idleRecord(record, occupied);
      if (!idle) throw new StationStartError('All shared station hosts are in use', 503);
      await this.retire(idle.path);
    }
  }

  private idleRecord(exclude: PackageRecord, occupied: (station: PackageStation) => boolean) {
    return [...this.records.values()]
      .filter(
        candidate => candidate !== exclude && candidate.binding && this.current(candidate) && !this.isOccupied(candidate.binding, occupied),
      )
      .sort((a, b) => a.lastUsed - b.lastUsed)[0];
  }

  private async launch(record: PackageRecord, archive: string, occupied: (station: PackageStation) => boolean): Promise<PackageStation> {
    let workspace: string | undefined;
    let child: ChildProcess | undefined;
    try {
      await this.makeRoom(record, occupied);
      const stagingRoot = await this.getWorkspaceRoot();
      if (record.retired || this.closed) throw new StationStartError('Shared station manager is shutting down', 503);
      workspace = await mkdtemp(join(stagingRoot, 'station-'));
      const sourceCopy = join(workspace, 'package.pst');
      await copyVerifiedArchive(archive, sourceCopy, record.snapshot, record.metadata.sha256);
      if (record.retired || this.closed) throw new StationStartError('Shared station manager is shutting down', 503);
      const destination = join(workspace, 'station');
      await this.unpack(sourceCopy, destination, record);
      await rm(sourceCopy, {force: true});
      if (record.retired || this.records.get(record.path) !== record || !currentSnapshot(archive, this.root, record.snapshot))
        throw new StationStartError('Station package changed while starting', 409);
      const module = this.extractedPath(destination, 'station.wasm');
      const descriptor = await this.descriptorPath(destination);
      const [moduleStat, descriptorStat] = await Promise.all([stat(module), stat(descriptor)]).catch(() => []);
      if (!moduleStat?.isFile() || !descriptorStat?.isFile())
        throw new StationStartError('Verified WASM station files are unavailable', 422);
      const token = randomBytes(32).toString('hex');
      let port: number;
      // a station that starts at the same moment may not have taken its port yet, and then it is given out again
      do [port] = await freePorts(1);
      while ([...this.records.values()].some(other => other.child && other.port === port));
      child = spawn(this.hostProgram, ['--module', module, '--descriptor', descriptor, '--port', String(port)], {
        cwd: destination,
        // the host keeps its runs under PAPERBOAT_HOME: the share's own folder, never the host user's
        env: {...this.hostEnvironment(token), PAPERBOAT_HOME: this.shareHome},
        shell: false,
        stdio: 'ignore',
      });
      keep(child);
      record.workspace = workspace;
      record.child = child;
      record.port = port;
      child.once('exit', () => {
        if (record.child !== child) return;
        record.child = undefined;
        record.binding = undefined;
        this.cleanupWorkspace(record);
      });
      child.once('error', () => {
        if (record.child !== child) return;
        record.child = undefined;
        record.binding = undefined;
        this.cleanupWorkspace(record);
      });
      await this.ready(child, port, token);
      if (
        record.retired ||
        this.records.get(record.path) !== record ||
        !alive(child) ||
        !currentSnapshot(archive, this.root, record.snapshot)
      )
        throw new StationStartError('Station host stopped while starting', 503);
      const binding: PackageStation = {
        path: record.path,
        metadata: record.metadata,
        port,
        token,
        current: () => this.current(record),
      };
      record.binding = binding;
      record.lastUsed = Date.now();
      return binding;
    } catch (error) {
      if (child) await stopChild(child);
      if (record.workspaceCleanup) await record.workspaceCleanup;
      if (workspace) await rm(workspace, {recursive: true, force: true});
      if (record.child === child) {
        record.child = undefined;
        record.binding = undefined;
        record.workspace = undefined;
      }
      if (error instanceof StationStartError) throw error;
      throw new StationStartError('Station host could not start', 503);
    } finally {
      record.starting = undefined;
      this.inFlight--;
    }
  }

  private async unpack(archive: string, destination: string, record: PackageRecord) {
    const child = spawn(this.engine, ['unpack', archive, '--dir', destination, '--json-stream'], {
      cwd: this.appDir,
      env: this.readerEnvironment(),
      shell: false,
      stdio: ['ignore', 'pipe', 'pipe'],
    });
    record.reader = child;
    let stdout = '';
    let stderrBytes = 0;
    let overflow = false;
    child.stdout?.on('data', chunk => {
      stdout += String(chunk);
      if (stdout.length > 256 * 1024) {
        overflow = true;
        child.kill();
      }
    });
    child.stderr?.on('data', chunk => {
      stderrBytes += Buffer.isBuffer(chunk) ? chunk.length : Buffer.byteLength(String(chunk));
      if (stderrBytes > 256 * 1024) {
        overflow = true;
        child.kill();
      }
    });
    let timedOut = false;
    const timeout = setTimeout(() => {
      timedOut = true;
      child.kill();
      setTimeout(() => {
        if (alive(child)) child.kill('SIGKILL');
      }, 1000).unref();
    }, unpackTimeoutMs);
    try {
      const [code] = (await once(child, 'close')) as [number | null, NodeJS.Signals | null];
      if (timedOut) throw new StationStartError('Station package verification timed out', 503);
      if (code !== 0 || overflow) throw new StationStartError('Station package verification failed', 422);
      const result = stdout
        .split(/\r?\n/)
        .map(line => {
          try {
            return JSON.parse(line) as {event?: string; ok?: boolean};
          } catch {
            return undefined;
          }
        })
        .findLast(row => row?.event === 'result');
      if (!result?.ok) throw new StationStartError('Station package verification failed', 422);
    } catch (error) {
      if (error instanceof StationStartError) throw error;
      throw new StationStartError('Station package reader is unavailable', 503);
    } finally {
      if (record.reader === child) record.reader = undefined;
      clearTimeout(timeout);
    }
  }

  private async ready(child: ChildProcess, port: number, token: string) {
    const deadline = Date.now() + hostReadyTimeoutMs;
    const url = `http://${host}:${port}/paperboat/station.js`;
    while (Date.now() < deadline) {
      if (!alive(child)) throw new StationStartError('Station host exited before readiness', 503);
      const publicProbe = await fetch(url, {
        redirect: 'manual',
        signal: AbortSignal.timeout(1000),
      }).catch(() => undefined);
      const privateProbe = await fetch(url, {
        redirect: 'manual',
        signal: AbortSignal.timeout(1000),
        headers: {'X-Paperboat-Station-Token': token},
      }).catch(() => undefined);
      const protectedReady = publicProbe?.status === 403 && privateProbe?.status === 200;
      await publicProbe?.body?.cancel();
      await privateProbe?.body?.cancel();
      if (protectedReady) {
        return;
      }
      await delay(100);
    }
    throw new StationStartError('Station host did not become ready', 503);
  }

  private extractedPath(workspace: string, relativePath: string) {
    if (
      !relativePath ||
      relativePath.startsWith('/') ||
      relativePath.includes('\\') ||
      /[\p{C}:]/u.test(relativePath) ||
      relativePath.split('/').some(part => !part || part === '.' || part === '..')
    )
      throw new StationStartError('Station package path is unsafe', 422);
    const path = resolve(workspace, ...relativePath.split('/'));
    const fromRoot = relative(workspace, path);
    if (!fromRoot || fromRoot === '..' || fromRoot.startsWith('..' + '/') || isAbsolute(fromRoot))
      throw new StationStartError('Station package path is unsafe', 422);
    try {
      if (!samePath(realpathSync(path), path)) throw new StationStartError('Station package path is unsafe', 422);
    } catch (error) {
      if (error instanceof StationStartError) throw error;
    }
    return path;
  }

  private async descriptorPath(workspace: string) {
    const manifestPath = this.extractedPath(workspace, 'station.toml');
    const file = await stat(manifestPath, {bigint: true}).catch(() => undefined);
    if (!file?.isFile() || file.size > 1024n * 1024n) throw new StationStartError('Station manifest is unavailable', 422);
    let manifest: Record<string, unknown>;
    try {
      manifest = parse(await readFile(manifestPath, 'utf8')) as Record<string, unknown>;
    } catch {
      throw new StationStartError('Station manifest is invalid', 422);
    }
    const station = manifest.station;
    if (!station || typeof station !== 'object' || Array.isArray(station)) throw new StationStartError('Station manifest is invalid', 422);
    const path = (station as Record<string, unknown>).descriptor ?? 'descriptor.toml';
    if (typeof path !== 'string') throw new StationStartError('Station descriptor path is invalid', 422);
    return this.extractedPath(workspace, path);
  }

  private hostEnvironment(stationToken?: string) {
    const env: NodeJS.ProcessEnv = {PATH: process.env.PATH ?? '', PAPERBOAT_APP_DIR: this.appDir};
    if (stationToken) {
      env.PAPERBOAT_STATION_TOKEN = stationToken;
      env.PAPERBOAT_STATION_ROOT = this.root; // the shared hub: the station host reads a flow's files only inside it
    }
    for (const key of ['SystemRoot', 'WINDIR']) if (process.env[key]) env[key] = process.env[key];
    return env;
  }

  private readerEnvironment() {
    return {
      ...this.hostEnvironment(),
      ...(process.env.PAPERBOAT_HOME ? {PAPERBOAT_HOME: process.env.PAPERBOAT_HOME} : {}),
      ...(process.env.PAPERBOAT_BIN ? {PAPERBOAT_BIN: process.env.PAPERBOAT_BIN} : {}),
      PAPERBOAT_ROOT: this.appDir,
    };
  }

  private cleanupWorkspace(record: PackageRecord) {
    const workspace = record.workspace;
    record.workspace = undefined;
    if (workspace)
      record.workspaceCleanup = rm(workspace, {recursive: true, force: true}).then(
        () => undefined,
        () => undefined,
      );
  }
}

function samePath(a: string, b: string) {
  const left = resolve(a);
  const right = resolve(b);
  return process.platform === 'win32' ? left.toLowerCase() === right.toLowerCase() : left === right;
}

export function installedStationHost(paperboatBin: string) {
  return join(dirname(paperboatBin), 'paperboat-station');
}
