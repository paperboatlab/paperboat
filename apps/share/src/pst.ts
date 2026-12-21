import {createHash} from 'node:crypto';
import {open, realpath} from 'node:fs/promises';
import {join, resolve} from 'node:path';
import {inflateRawSync} from 'node:zlib';
import {parse} from 'smol-toml';

export type PstMetadata = {name: string; version: string; sha256: string; module: string; descriptor: string};
export type FileSnapshot = {dev: bigint; ino: bigint; size: bigint; mtimeNs: bigint; ctimeNs: bigint};

// Discovery reads only small metadata entries. Start uses Simplicial's verified unpacker on the same archive digest.
const maxArchiveBytes = 512 * 1024 * 1024;
const maxExpandedBytes = 512 * 1024 * 1024;
const maxMetadataBytes = 1024 * 1024;
const maxEntries = 4096;
const maxDirectoryBytes = 16 * 1024 * 1024;

type Entry = {name: string; method: number; flags: number; crc: number; compressed: number; expanded: number; local: number};

function sameSnapshot(a: FileSnapshot, b: FileSnapshot) {
  return a.dev === b.dev && a.ino === b.ino && a.size === b.size && a.mtimeNs === b.mtimeNs && a.ctimeNs === b.ctimeNs;
}

function samePath(a: string, b: string) {
  const left = resolve(a);
  const right = resolve(b);
  return process.platform === 'win32' ? left.toLowerCase() === right.toLowerCase() : left === right;
}

export function snapshotKey(s: FileSnapshot) {
  return [s.dev, s.ino, s.size, s.mtimeNs, s.ctimeNs].join('/');
}

function safeRelativePath(path: unknown) {
  if (
    typeof path !== 'string' ||
    !path ||
    path.startsWith('/') ||
    path.includes('\\') ||
    /[\p{C}:]/u.test(path) ||
    path.split('/').some(part => !part || part === '.' || part === '..')
  )
    throw Error('Unsafe station package path');
  return path;
}

async function readAt(file: Awaited<ReturnType<typeof open>>, position: number, length: number) {
  if (!Number.isSafeInteger(position) || position < 0 || !Number.isSafeInteger(length) || length < 0) throw Error('Invalid archive range');
  const out = Buffer.allocUnsafe(length);
  let at = 0;
  while (at < length) {
    const {bytesRead} = await file.read(out, at, length - at, position + at);
    if (!bytesRead) throw Error('Truncated station package');
    at += bytesRead;
  }
  return out;
}

const crcTable = (() => {
  const table = new Uint32Array(256);
  for (let i = 0; i < table.length; i++) {
    let c = i;
    for (let bit = 0; bit < 8; bit++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
    table[i] = c >>> 0;
  }
  return table;
})();

function crc32(bytes: Buffer) {
  let crc = 0xffffffff;
  for (const byte of bytes) crc = (crcTable[(crc ^ byte) & 0xff] ?? 0) ^ (crc >>> 8);
  return (crc ^ 0xffffffff) >>> 0;
}

function archiveName(bytes: Buffer) {
  const name = new TextDecoder('utf-8', {fatal: true}).decode(bytes);
  if (
    !name ||
    name.startsWith('/') ||
    name.includes('\\') ||
    /[\p{C}:]/u.test(name) ||
    name.split('/').some((part, i, all) => part === '.' || part === '..' || (!part && i !== all.length - 1))
  )
    throw Error('Unsafe station package entry');
  return name;
}

async function entriesOf(file: Awaited<ReturnType<typeof open>>, size: number) {
  if (size > maxArchiveBytes || size < 22) throw Error('Station package is outside the archive size limit');
  const tailLength = Math.min(size, 65_557);
  const tailStart = size - tailLength;
  const tail = await readAt(file, tailStart, tailLength);
  let end = -1;
  for (let i = tail.length - 22; i >= 0; i--) {
    if (tail.readUInt32LE(i) !== 0x06054b50) continue;
    if (i + 22 + tail.readUInt16LE(i + 20) === tail.length) {
      end = i;
      break;
    }
  }
  if (end < 0) throw Error('Invalid station package directory');
  const disk = tail.readUInt16LE(end + 4);
  const directoryDisk = tail.readUInt16LE(end + 6);
  const diskEntries = tail.readUInt16LE(end + 8);
  const count = tail.readUInt16LE(end + 10);
  const directorySize = tail.readUInt32LE(end + 12);
  const directoryOffset = tail.readUInt32LE(end + 16);
  if (
    disk !== 0 ||
    directoryDisk !== 0 ||
    diskEntries !== count ||
    count === 0xffff ||
    directorySize === 0xffffffff ||
    directoryOffset === 0xffffffff ||
    count > maxEntries ||
    directorySize > maxDirectoryBytes ||
    directoryOffset + directorySize > tailStart + end
  )
    throw Error('Station package directory is outside the supported limits');
  const directory = await readAt(file, directoryOffset, directorySize);
  const entries = new Map<string, Entry>();
  let at = 0;
  let expandedTotal = 0;
  for (let n = 0; n < count; n++) {
    if (at + 46 > directory.length || directory.readUInt32LE(at) !== 0x02014b50) throw Error('Invalid station package entry');
    const madeBy = directory.readUInt16LE(at + 4) >>> 8;
    const flags = directory.readUInt16LE(at + 8);
    const method = directory.readUInt16LE(at + 10);
    const crc = directory.readUInt32LE(at + 16);
    const compressed = directory.readUInt32LE(at + 20);
    const expanded = directory.readUInt32LE(at + 24);
    const nameLength = directory.readUInt16LE(at + 28);
    const extraLength = directory.readUInt16LE(at + 30);
    const commentLength = directory.readUInt16LE(at + 32);
    const startDisk = directory.readUInt16LE(at + 34);
    const external = directory.readUInt32LE(at + 38);
    const local = directory.readUInt32LE(at + 42);
    const recordSize = 46 + nameLength + extraLength + commentLength;
    if (at + recordSize > directory.length) throw Error('Truncated station package entry');
    const name = archiveName(directory.subarray(at + 46, at + 46 + nameLength));
    const unixMode = madeBy === 3 ? external >>> 16 : 0;
    const type = unixMode & 0xf000;
    if (
      (flags & 0x2041) !== 0 ||
      (method !== 0 && method !== 8) ||
      startDisk !== 0 ||
      compressed === 0xffffffff ||
      expanded === 0xffffffff ||
      local === 0xffffffff ||
      expanded > maxExpandedBytes ||
      type === 0xa000
    )
      throw Error('Unsupported or unsafe station package entry');
    expandedTotal += expanded;
    if (!Number.isSafeInteger(expandedTotal) || expandedTotal > maxExpandedBytes)
      throw Error('Station package exceeds the expanded size limit');
    const key = name.toLowerCase();
    if (entries.has(key)) throw Error('Duplicate station package entry');
    entries.set(key, {name, method, flags, crc, compressed, expanded, local});
    at += recordSize;
  }
  if (at !== directory.length) throw Error('Unexpected station package directory data');
  return entries;
}

async function readEntry(file: Awaited<ReturnType<typeof open>>, entry: Entry, maxBytes: number) {
  if (entry.expanded > maxBytes || entry.compressed > maxArchiveBytes) throw Error('Station package metadata is too large');
  const header = await readAt(file, entry.local, 30);
  if (header.readUInt32LE(0) !== 0x04034b50) throw Error('Invalid station package entry header');
  const flags = header.readUInt16LE(6);
  const method = header.readUInt16LE(8);
  const nameLength = header.readUInt16LE(26);
  const extraLength = header.readUInt16LE(28);
  const localName = archiveName(await readAt(file, entry.local + 30, nameLength));
  if (localName !== entry.name || flags !== entry.flags || method !== entry.method) throw Error('Station package entry changed');
  const compressed = await readAt(file, entry.local + 30 + nameLength + extraLength, entry.compressed);
  const data = entry.method === 0 ? compressed : inflateRawSync(compressed, {maxOutputLength: maxBytes});
  if (data.length !== entry.expanded || crc32(data) !== entry.crc) throw Error('Station package metadata checksum failed');
  return data;
}

function metadataString(value: unknown, fallback?: string) {
  if (value === undefined && fallback !== undefined) return fallback;
  if (typeof value !== 'string' || !value.trim() || value.length > 256 || /[\p{C}]/u.test(value)) throw Error('Invalid station metadata');
  return value;
}

export async function inspectPst(root: string, relative: string): Promise<{metadata: PstMetadata; snapshot: FileSnapshot}> {
  safeRelativePath(relative);
  if (!relative.toLowerCase().endsWith('.pst')) throw Error('Expected a station package');
  const path = join(root, ...relative.split('/'));
  if (!samePath(await realpath(path), path)) throw Error('Expected a package file inside the hub');
  const file = await open(path, 'r');
  try {
    const stat = await file.stat({bigint: true});
    if (!stat.isFile() || stat.size > BigInt(maxArchiveBytes)) throw Error('Station package is outside the archive size limit');
    const snapshot: FileSnapshot = {dev: stat.dev, ino: stat.ino, size: stat.size, mtimeNs: stat.mtimeNs, ctimeNs: stat.ctimeNs};
    const entries = await entriesOf(file, Number(stat.size));
    const packageEntry = entries.get('package.json');
    const stationEntry = entries.get('station.toml');
    if (!packageEntry || !stationEntry || packageEntry.name !== 'PACKAGE.json' || stationEntry.name !== 'station.toml')
      throw Error('Station package needs PACKAGE.json and station.toml');
    if (packageEntry.expanded > maxMetadataBytes || stationEntry.expanded > maxMetadataBytes)
      throw Error('Station package metadata is too large');
    const packageJson = JSON.parse((await readEntry(file, packageEntry, maxMetadataBytes)).toString('utf8')) as Record<string, unknown>;
    const manifest = parse((await readEntry(file, stationEntry, maxMetadataBytes)).toString('utf8')) as Record<string, unknown>;
    const station = manifest.station;
    if (!station || typeof station !== 'object' || Array.isArray(station)) throw Error('Station package has no station metadata');
    const stationFields = station as Record<string, unknown>;
    const name = metadataString(stationFields.name, metadataString(packageJson.name));
    const version = metadataString(stationFields.version, metadataString(packageJson.version, '0.1.0'));
    if (name !== packageJson.name || version !== String(packageJson.version ?? '0.1.0'))
      throw Error('Station package identity does not match its manifest');
    const module = packageJson.module;
    if (!module || typeof module !== 'object' || Array.isArray(module)) throw Error('Station package has no WebAssembly module');
    const moduleFields = module as Record<string, unknown>;
    const modulePath = safeRelativePath(moduleFields.path);
    if (typeof moduleFields.sha256 !== 'string' || !/^[a-f0-9]{64}$/.test(moduleFields.sha256))
      throw Error('Station package module has no valid digest');
    if (moduleFields.abi !== undefined && moduleFields.abi !== 2) throw Error('Station package module uses an unsupported ABI');
    if (entries.get(modulePath.toLowerCase())?.name !== modulePath) throw Error('Station package module is missing');
    const descriptor = safeRelativePath(stationFields.descriptor ?? 'descriptor.toml');
    if (entries.get(descriptor.toLowerCase())?.name !== descriptor) throw Error('Station package descriptor is missing');
    const hash = createHash('sha256');
    const buffer = Buffer.allocUnsafe(1024 * 1024);
    let position = 0;
    while (position < Number(stat.size)) {
      const length = Math.min(buffer.length, Number(stat.size) - position);
      const {bytesRead} = await file.read(buffer, 0, length, position);
      if (!bytesRead) throw Error('Station package changed while reading');
      hash.update(buffer.subarray(0, bytesRead));
      position += bytesRead;
    }
    const after = await file.stat({bigint: true});
    const afterSnapshot: FileSnapshot = {dev: after.dev, ino: after.ino, size: after.size, mtimeNs: after.mtimeNs, ctimeNs: after.ctimeNs};
    if (!sameSnapshot(snapshot, afterSnapshot) || !samePath(await realpath(path), path))
      throw Error('Station package changed while reading');
    return {
      snapshot,
      metadata: {name, version, sha256: hash.digest('hex'), module: modulePath, descriptor},
    };
  } finally {
    await file.close();
  }
}
