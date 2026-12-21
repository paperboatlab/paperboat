import {createHash, randomBytes} from 'node:crypto';
import {spawn, type ChildProcess} from 'node:child_process';
import {once} from 'node:events';
import {existsSync, realpathSync, statSync} from 'node:fs';
import {mkdir, mkdtemp, open, realpath, rm, rmdir, stat} from 'node:fs/promises';
import net from 'node:net';
import {dirname, isAbsolute, join, relative, resolve} from 'node:path';
import {tmpdir} from 'node:os';
import {setTimeout as delay} from 'node:timers/promises';
import {inspectPst, snapshotKey, type FileSnapshot, type PstMetadata} from './pst.ts';
import type {PackageStation, StationMetadata} from './station.ts';

const host = '127.0.0.1';
const maxPackages = 64;
const maxRunning = 8;
const maxStarts = 2;
const unpackTimeoutMs = 60_000;
const hostReadyTimeoutMs = 10_000;

type PackageRecord = {
  path: string;
  info: PstMetadata;
  snapshot: FileSnapshot;
  binding?: PackageStation;
  child?: ChildProcess;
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

function safeHubPath(root: string, path: string) {
  if (
    !path ||
    path.startsWith('/') ||
    path.includes('\\') ||
    /[\p{C}:]/u.test(path) ||
    !path.toLowerCase().endsWith('.pst') ||
    path.split('/').some(part => !part || part === '.' || part === '..')
  )
    throw new StationStartError('Package is not an authorized hub path', 403);
  const file = resolve(root, ...path.split('/'));
  const fromRoot = relative(root, file);
  if (!fromRoot || fromRoot === '..' || fromRoot.startsWith('..' + '/') || isAbsolute(fromRoot))
    throw new StationStartError('Package is not an authorized hub path', 403);
  return file;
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

async function freePort() {
  const server = net.createServer().listen(0, host);
  await once(server, 'listening');
  const port = (server.address() as net.AddressInfo).port;
  server.close();
  await once(server, 'close');
  return port;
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
    if (!before.isFile() || snapshotKey(beforeSnapshot) !== snapshotKey(expected) || before.size > 512n * 1024n * 1024n)
      throw new StationStartError('Station package changed after resolution', 409);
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

function stationMetadata(info: PstMetadata): StationMetadata {
  return {name: info.name, version: info.version, sha256: info.sha256};
}

// One manager per hub coalesces starts and owns each host and extracted package directory.
export class StationLifecycle {
  private readonly records = new Map<string, PackageRecord>();
  private readonly inspections = new Map<string, ReturnType<typeof inspectPst>>();
  private readonly workspaceRoot: string;
  private inFlight = 0;
  private readonly root: string;
  private readonly engine: string;
  private readonly hostProgram: string;
  private readonly appDir: string;

  constructor(root: string, engine: string, hostProgram: string, appDir: string) {
    this.root = root;
    this.engine = engine;
    this.hostProgram = hostProgram;
    this.appDir = appDir;
    this.workspaceRoot = join(tmpdir(), 'paperboat-shared-stations');
  }

  async discover(rows: readonly unknown[]): Promise<Map<string, StationMetadata>> {
    const paths = new Set<string>();
    for (const row of rows) {
      const path = (row as {kind?: unknown; path?: unknown} | null)?.kind === 'file' ? (row as {path?: unknown}).path : undefined;
      if (typeof path === 'string' && path.toLowerCase().endsWith('.pst') && paths.size < maxPackages) paths.add(path);
    }
    for (const path of this.records.keys()) if (!paths.has(path)) this.retire(path);
    const found = new Map<string, StationMetadata>();
    let inspectedBytes = 0;
    for (const path of paths) {
      try {
        const file = safeHubPath(this.root, path);
        if (!samePath(await realpath(file), file)) throw new StationStartError('Package is not an authorized hub path', 403);
        const fileStat = await stat(file, {bigint: true});
        const snapshot: FileSnapshot = {
          dev: fileStat.dev,
          ino: fileStat.ino,
          size: fileStat.size,
          mtimeNs: fileStat.mtimeNs,
          ctimeNs: fileStat.ctimeNs,
        };
        let record = this.records.get(path);
        if (!record || snapshotKey(record.snapshot) !== snapshotKey(snapshot)) {
          inspectedBytes += Number(snapshot.size);
          if (inspectedBytes > 2 * 1024 * 1024 * 1024) {
            this.retire(path);
            continue;
          }
          const inspected = await this.inspect(path);
          record = this.records.get(path);
          if (record && record.info.sha256 !== inspected.metadata.sha256) this.retire(path);
          record = this.records.get(path);
          if (record) {
            record.info = inspected.metadata;
            record.snapshot = inspected.snapshot;
          } else {
            record = {path, info: inspected.metadata, snapshot: inspected.snapshot, retired: false};
            this.records.set(path, record);
          }
        }
        if (record && !record.retired) found.set(path, stationMetadata(record.info));
      } catch {
        this.retire(path);
      }
    }
    return found;
  }

  activeStations() {
    return [...this.records.values()].flatMap(record => (record.binding && this.current(record) ? [record.binding] : []));
  }

  sweep() {
    for (const [path, record] of this.records) {
      if (record.binding && !this.current(record)) this.retire(path);
      else if ((record.starting || record.reader) && !currentSnapshot(safeHubPath(this.root, path), this.root, record.snapshot))
        this.retire(path);
    }
  }

  async start(path: string, expectedDigest: string): Promise<PackageStation> {
    const file = safeHubPath(this.root, path);
    if (!/^[a-f0-9]{64}$/.test(expectedDigest)) throw new StationStartError('Package identity is missing', 409);
    let inspected: {metadata: PstMetadata; snapshot: FileSnapshot};
    try {
      inspected = await this.inspect(path);
    } catch {
      this.retire(path);
      throw new StationStartError('Station package is invalid or unavailable', 422);
    }
    let record = this.records.get(path);
    if (record && record.info.sha256 !== inspected.metadata.sha256) this.retire(path);
    record = this.records.get(path);
    if (expectedDigest !== inspected.metadata.sha256) throw new StationStartError('Station package changed after resolution', 409);
    if (record?.binding && this.current(record)) {
      record.snapshot = inspected.snapshot;
      return record.binding;
    }
    if (record?.starting) return record.starting;
    if (this.activeStations().length + this.inFlight >= maxRunning) throw new StationStartError('Too many active shared stations', 503);
    if (this.inFlight >= maxStarts) throw new StationStartError('Shared station host capacity is busy', 503);
    if (!existsSync(this.engine) || !existsSync(this.hostProgram))
      throw new StationStartError('The installed station runtime is unavailable', 503);
    if (!record) {
      record = {path, info: inspected.metadata, snapshot: inspected.snapshot, retired: false};
      this.records.set(path, record);
    } else {
      record.info = inspected.metadata;
      record.snapshot = inspected.snapshot;
      record.retired = false;
    }
    record.starting = this.launch(record, file);
    return record.starting;
  }

  async close() {
    const pending = [...this.records.keys()].map(path => this.retire(path));
    await Promise.all(pending);
    await rmdir(this.workspaceRoot).catch(() => undefined);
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

  private async launch(record: PackageRecord, archive: string): Promise<PackageStation> {
    this.inFlight++;
    let workspace: string | undefined;
    let child: ChildProcess | undefined;
    try {
      await mkdir(this.workspaceRoot, {recursive: true, mode: 0o700});
      workspace = await mkdtemp(join(this.workspaceRoot, 'station-'));
      const sourceCopy = join(workspace, 'package.pst');
      await copyVerifiedArchive(archive, sourceCopy, record.snapshot, record.info.sha256);
      const destination = join(workspace, 'station');
      const unpacked = await this.unpack(sourceCopy, destination, record);
      await rm(sourceCopy, {force: true});
      if (!unpacked || unpacked.name !== record.info.name || unpacked.version !== record.info.version)
        throw new StationStartError('Station package identity failed verification', 422);
      if (record.retired || this.records.get(record.path) !== record || !currentSnapshot(archive, this.root, record.snapshot))
        throw new StationStartError('Station package changed while starting', 409);
      const module = this.extractedPath(destination, record.info.module);
      const descriptor = this.extractedPath(destination, record.info.descriptor);
      if (!existsSync(module) || !existsSync(descriptor)) throw new StationStartError('Verified station files are unavailable', 422);
      const token = randomBytes(32).toString('hex');
      const port = await freePort();
      child = spawn(this.hostProgram, ['--module', module, '--descriptor', descriptor, '--port', String(port)], {
        cwd: destination,
        env: this.hostEnvironment(),
        shell: false,
        stdio: 'ignore',
      });
      record.workspace = workspace;
      record.child = child;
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
      await this.ready(child, port);
      if (
        record.retired ||
        this.records.get(record.path) !== record ||
        !alive(child) ||
        !currentSnapshot(archive, this.root, record.snapshot)
      )
        throw new StationStartError('Station host stopped while starting', 503);
      const binding: PackageStation = {
        path: record.path,
        metadata: stationMetadata(record.info),
        port,
        token,
        current: () => this.current(record),
      };
      record.binding = binding;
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
            return JSON.parse(line) as {event?: string; ok?: boolean; name?: string; version?: string};
          } catch {
            return undefined;
          }
        })
        .findLast(row => row?.event === 'result');
      if (!result?.ok || typeof result.name !== 'string' || typeof result.version !== 'string')
        throw new StationStartError('Station package verification failed', 422);
      return {name: result.name, version: result.version};
    } catch (error) {
      if (error instanceof StationStartError) throw error;
      throw new StationStartError('Station package reader is unavailable', 503);
    } finally {
      if (record.reader === child) record.reader = undefined;
      clearTimeout(timeout);
    }
  }

  private async ready(child: ChildProcess, port: number) {
    const deadline = Date.now() + hostReadyTimeoutMs;
    while (Date.now() < deadline) {
      if (!alive(child)) throw new StationStartError('Station host exited before readiness', 503);
      const response = await fetch(`http://${host}:${port}/paperboat/station.js`, {
        redirect: 'manual',
        signal: AbortSignal.timeout(1000),
      }).catch(() => undefined);
      if (response?.status === 200) {
        await response.body?.cancel();
        return;
      }
      await response?.body?.cancel();
      await delay(100);
    }
    throw new StationStartError('Station host did not become ready', 503);
  }

  private extractedPath(workspace: string, relativePath: string) {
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

  private hostEnvironment() {
    const env: NodeJS.ProcessEnv = {PATH: process.env.PATH ?? '', PAPERBOAT_APP_DIR: this.appDir};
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
