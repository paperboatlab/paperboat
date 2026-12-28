// The hub's page in a browser: the Launcher's page (apps/launcher/src/web.tsx), built beside the share's own program
// (scripts/bundle.ts) and served at the hub's address to who is signed in. Its files are those found in that folder as the
// gateway starts, each served by its own name; a name that is not among them is no file of the page.
import {existsSync, readdirSync, readFileSync} from 'node:fs';
import type {ServerResponse} from 'node:http';
import {extname, join, relative, sep} from 'node:path';

const TYPES: Record<string, string> = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.webp': 'image/webp',
  '.woff2': 'font/woff2',
  '.woff': 'font/woff',
  '.ttf': 'font/ttf',
};
/** What every file of the page is served with: it runs its own script files and no other, and no page frames it. */
const POLICY =
  "default-src 'self'; script-src 'self'; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; font-src 'self' data:";

export type PageFile = {type: string; body: Buffer};

/** The page's files in `dir`, by their names from there; none where it was not built. */
export function pageFiles(dir: string) {
  const files = new Map<string, PageFile>();
  if (!existsSync(dir)) return files;
  for (const entry of readdirSync(dir, {recursive: true, withFileTypes: true})) {
    const type = TYPES[extname(entry.name)];
    if (!entry.isFile() || !type) continue;
    const path = join(entry.parentPath, entry.name);
    files.set(relative(dir, path).split(sep).join('/'), {type, body: readFileSync(path)});
  }
  return files;
}

export function sendPageFile(res: ServerResponse, file: PageFile) {
  res.writeHead(200, {'content-type': file.type, 'content-length': file.body.length, 'content-security-policy': POLICY}).end(file.body);
}
