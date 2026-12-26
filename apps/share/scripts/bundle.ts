import {build} from 'esbuild';
import {copyFileSync, mkdirSync} from 'node:fs';
import {dirname, join} from 'node:path';
import {fileURLToPath} from 'node:url';

await build({entryPoints: ['src/main.ts'], outfile: 'dist/main.mjs', platform: 'node', target: 'node22', bundle: true, format: 'esm'});
const kit = dirname(fileURLToPath(import.meta.resolve('@paperboatlab/ui/sign-in-server')));
for (const file of [
  'marks/paperboat/horizontal.svg',
  'marks/paperboat/favicon-16.svg',
  'fonts/schibsted-grotesk.woff2',
  'fonts/ibm-plex-mono-500.woff2',
]) {
  const destination = join('dist', file);
  mkdirSync(dirname(destination), {recursive: true});
  copyFileSync(join(kit, file), destination);
}
