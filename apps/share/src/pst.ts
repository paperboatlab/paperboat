import {createHash} from 'node:crypto';
import {open, realpath} from 'node:fs/promises';
import {isAbsolute, relative, resolve} from 'node:path';

export type FileSnapshot = {dev: bigint; ino: bigint; size: bigint; mtimeNs: bigint; ctimeNs: bigint};
export type PstFile = {file: string; snapshot: FileSnapshot; sha256: string};

function samePath(a: string, b: string) {
  const left = resolve(a);
  const right = resolve(b);
  return process.platform === 'win32' ? left.toLowerCase() === right.toLowerCase() : left === right;
}

export function snapshotKey(s: FileSnapshot) {
  return [s.dev, s.ino, s.size, s.mtimeNs, s.ctimeNs].join('/');
}

export function safeHubPath(root: string, path: string) {
  if (
    !path ||
    path.startsWith('/') ||
    path.includes('\\') ||
    /[\p{C}:]/u.test(path) ||
    !path.toLowerCase().endsWith('.pst') ||
    path.split('/').some(part => !part || part === '.' || part === '..')
  )
    throw Error('Expected an authorized hub station path');
  const file = resolve(root, ...path.split('/'));
  const fromRoot = relative(root, file);
  if (!fromRoot || fromRoot === '..' || fromRoot.startsWith('..' + '/') || fromRoot.startsWith('..' + '\\') || isAbsolute(fromRoot))
    throw Error('Expected an authorized hub station path');
  return file;
}

// Name and version validity come from Simplicial's desktop `hubs::stations` reader. This bounded read only pins the
// visible file's bytes to a digest and snapshot; Simplicial's verified unpacker validates the archive before a host starts.
export async function inspectPst(root: string, relativePath: string): Promise<PstFile> {
  const file = safeHubPath(root, relativePath);
  if (!samePath(await realpath(file), file)) throw Error('Expected a direct package file inside the hub');
  const handle = await open(file, 'r');
  try {
    const before = await handle.stat({bigint: true});
    if (!before.isFile()) throw Error('Expected a regular station package file');
    const snapshot: FileSnapshot = {
      dev: before.dev,
      ino: before.ino,
      size: before.size,
      mtimeNs: before.mtimeNs,
      ctimeNs: before.ctimeNs,
    };
    const digest = createHash('sha256');
    const buffer = Buffer.allocUnsafe(1024 * 1024);
    let position = 0;
    while (position < Number(before.size)) {
      const {bytesRead} = await handle.read(buffer, 0, Math.min(buffer.length, Number(before.size) - position), position);
      if (!bytesRead) throw Error('Station package changed while reading');
      digest.update(buffer.subarray(0, bytesRead));
      position += bytesRead;
    }
    const after = await handle.stat({bigint: true});
    const afterSnapshot: FileSnapshot = {
      dev: after.dev,
      ino: after.ino,
      size: after.size,
      mtimeNs: after.mtimeNs,
      ctimeNs: after.ctimeNs,
    };
    if (snapshotKey(snapshot) !== snapshotKey(afterSnapshot) || !samePath(await realpath(file), file))
      throw Error('Station package changed while reading');
    return {file, snapshot, sha256: digest.digest('hex')};
  } finally {
    await handle.close();
  }
}
