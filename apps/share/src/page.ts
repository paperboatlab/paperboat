// The hub's page in a browser: the Launcher's page (apps/launcher/src/web.tsx), built beside the share's own program
// (package.json's build) and served at the hub's address to who is signed in. Its files are those found in that folder as
// the gateway starts, each served by its own name; a name that is not among them is no file of the page. Every file but
// index.html is named by what it holds (apps/launcher/scripts/page.ts), so a browser keeps it for good and asks for
// index.html anew; text goes compressed.
import {existsSync, readdirSync, readFileSync} from 'node:fs';
import type {IncomingMessage, ServerResponse} from 'node:http';
import {extname, join, relative, sep} from 'node:path';
import {brotliCompressSync, constants, gzipSync} from 'node:zlib';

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

const PACK = {
  br: (body: Buffer) => brotliCompressSync(body, {params: {[constants.BROTLI_PARAM_QUALITY]: 9}}),
  gzip: (body: Buffer) => gzipSync(body, {level: 9}),
};
type Way = keyof typeof PACK;

export type PageFile = {type: string; body: Buffer; lasting: boolean; packed: Partial<Record<Way, Buffer>>};

/** The page's files in `dir`, by their names from there; none where it was not built. */
export function pageFiles(dir: string) {
  const files = new Map<string, PageFile>();
  if (!existsSync(dir)) return files;
  for (const entry of readdirSync(dir, {recursive: true, withFileTypes: true})) {
    const type = TYPES[extname(entry.name)];
    if (!entry.isFile() || !type) continue;
    const path = join(entry.parentPath, entry.name);
    const name = relative(dir, path).split(sep).join('/');
    files.set(name, {type, body: readFileSync(path), lasting: name !== 'index.html', packed: {}});
  }
  return files;
}

/** The compression a browser takes of those there are, the better one first. */
function wayFor(accepted = '') {
  const takes = accepted.split(',').flatMap(part => (/;\s*q=0(\.0*)?\s*$/.test(part) ? [] : [part.split(';')[0].trim()]));
  return (Object.keys(PACK) as Way[]).find(way => takes.includes(way));
}

export function sendPageFile(req: IncomingMessage, res: ServerResponse, file: PageFile) {
  const headers: Record<string, string | number> = {'content-type': file.type, 'content-security-policy': POLICY};
  // the sign-in is asked for all the same, and nothing between keeps a copy
  if (file.lasting) headers['cache-control'] = 'private, max-age=31536000, immutable';
  let body = file.body;
  // pictures and fonts are compressed as they are
  if (/^text\/|\/svg/.test(file.type)) {
    headers.vary = 'Accept-Encoding';
    const way = wayFor(req.headers['accept-encoding']?.toString());
    if (way) {
      body = file.packed[way] ??= PACK[way](file.body);
      headers['content-encoding'] = way;
    }
  }
  res.writeHead(200, {...headers, 'content-length': body.length}).end(body);
}
