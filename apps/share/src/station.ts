import {createHash} from 'node:crypto';
import {createReadStream, realpathSync, statSync} from 'node:fs';
import {join} from 'node:path';
import type {IncomingMessage, ServerResponse} from 'node:http';

export type StationMetadata = {name: string; version: string; sha256: string};
export type PackageStation = {
  path: string;
  metadata: StationMetadata;
  port: number;
  token: string;
  current: () => boolean;
};
export type RunningStation = {engine: string; port: number; path?: string; version?: string; sha256?: string};
export type StationDiscovery = {discover(rows: readonly unknown[]): Promise<Map<string, StationMetadata>>};

// Consume the operator's private bindings before child processes inherit the environment.
export function takeBindings(env: NodeJS.ProcessEnv): string | undefined {
  const raw = env.PAPERBOAT_SHARE_STATIONS;
  const legacy = env.PAPERBOAT_SHARE_STATION;
  delete env.PAPERBOAT_SHARE_STATIONS;
  delete env.PAPERBOAT_SHARE_STATION;
  if (legacy !== undefined) throw Error('PAPERBOAT_SHARE_STATION was replaced by PAPERBOAT_SHARE_STATIONS');
  return raw;
}

// The operator vouches for each running service and its manifest. Never unpack or execute hub content.
export async function provision(raw: string | undefined, root: string, hub: string): Promise<PackageStation[]> {
  if (raw === undefined) return [];
  let entries: unknown;
  try {
    entries = JSON.parse(raw);
  } catch {
    throw Error('Invalid shared station JSON');
  }
  if (!Array.isArray(entries) || entries.length > 64) throw Error('Expected a list of shared station grants');
  const paths = new Set<string>();
  const files = new Set<string>();
  const ports = new Set<number>();
  const identities = new Set<string>();
  const stations: PackageStation[] = [];
  for (const entry of entries) {
    if (!entry || typeof entry !== 'object' || Array.isArray(entry)) throw Error('Invalid shared station grant');
    const grant = entry as Record<string, unknown>;
    const {path, name, version, sha256, port, token} = grant;
    if (
      grant.hub !== hub ||
      grant.root !== root ||
      typeof path !== 'string' ||
      !path.endsWith('.pst') ||
      /[\\?:#\p{Cc}]/u.test(path) ||
      path.split('/').some(part => !part || part.startsWith('.')) ||
      typeof name !== 'string' ||
      !name.trim() ||
      name.length > 256 ||
      /\p{C}/u.test(name) ||
      typeof version !== 'string' ||
      !version.trim() ||
      version.length > 128 ||
      /\p{C}/u.test(version) ||
      typeof sha256 !== 'string' ||
      !/^[a-f0-9]{64}$/.test(sha256) ||
      typeof port !== 'number' ||
      !Number.isInteger(port) ||
      port < 1 ||
      port > 65535 ||
      typeof token !== 'string' ||
      !/^[a-f0-9]{64}$/.test(token)
    )
      throw Error('Invalid shared station grant');
    if (paths.has(path) || ports.has(port)) throw Error('Duplicate shared station path or port');
    const identity = JSON.stringify([name, version, sha256]);
    if (identities.has(identity)) throw Error('Duplicate shared station identity');
    const file = join(root, path);
    const fileIdentity = () => {
      if (realpathSync(file) !== file) throw Error('Expected a direct package path');
      const stat = statSync(file, {bigint: true});
      if (!stat.isFile()) throw Error('Expected a package file');
      return [stat.dev, stat.ino, stat.size, stat.ctimeNs].join('/');
    };
    const snapshot = fileIdentity();
    const fileKey = snapshot.split('/').slice(0, 2).join('/');
    if (files.has(fileKey)) throw Error('Duplicate shared station file');
    const digest = createHash('sha256');
    for await (const chunk of createReadStream(file)) digest.update(chunk);
    if (digest.digest('hex') !== sha256 || fileIdentity() !== snapshot) throw Error('Shared station package changed');
    const current = () => {
      try {
        return fileIdentity() === snapshot;
      } catch {
        return false;
      }
    };
    paths.add(path);
    files.add(fileKey);
    ports.add(port);
    identities.add(identity);
    stations.push({path, metadata: {name, version, sha256}, port, token, current});
  }
  return stations;
}

export function runningStations(
  scratchpad: number | undefined,
  packages: readonly PackageStation[],
  dynamic: readonly PackageStation[] = [],
): RunningStation[] {
  return [
    ...(scratchpad === undefined ? [] : [{engine: 'scratchpad', port: scratchpad}]),
    ...[...packages, ...dynamic]
      .filter(station => station.current())
      .map(({path, metadata, port}) => ({engine: metadata.name, port, path, version: metadata.version, sha256: metadata.sha256})),
  ];
}

// Keep the engine's guest visibility filter. Never add a row that was not returned by the app.
export async function listPackages(
  reply: IncomingMessage,
  res: ServerResponse,
  stations: readonly PackageStation[],
  discovery?: StationDiscovery,
): Promise<Map<string, StationMetadata>> {
  const chunks: Buffer[] = [];
  let size = 0;
  for await (const part of reply) {
    size += part.length;
    if (size > 16 * 1024 * 1024) throw Error('Hub listing too large');
    chunks.push(part);
  }
  const rows = JSON.parse(Buffer.concat(chunks).toString());
  if (!Array.isArray(rows)) throw Error('Invalid hub listing');
  const visible = new Map<string, StationMetadata>();
  for (const station of stations) if (station.current()) visible.set(station.path, station.metadata);
  try {
    for (const [path, metadata] of (await discovery?.discover(rows)) ?? []) visible.set(path, metadata);
  } catch {
    // Station discovery is optional to the ordinary shared file listing.
  }
  const authorized = new Map<string, StationMetadata>();
  for (const row of rows) {
    if (row?.kind !== 'file' || typeof row?.path !== 'string') continue;
    const metadata = visible.get(row.path);
    if (metadata) {
      row.station = metadata;
      authorized.set(row.path, metadata);
    } else if (row.path.toLowerCase().endsWith('.pst')) delete row.station;
  }
  const id = reply.headers['x-paperboat-server'];
  if (id) res.setHeader('x-paperboat-server', id);
  res.writeHead(200, {'content-type': 'application/json'}).end(JSON.stringify(rows));
  return authorized;
}
