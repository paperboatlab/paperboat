// Builds dist/: main.cjs, preload.cjs, app-preload.cjs and remote-preload.cjs (Electron's main process, the Launcher page's door, an app
// window's door, a remote hub's) and renderer/
// (the page: bundle, css, fonts, the app marks, index.html). `--watch` rebuilds the page on change.
import * as esbuild from 'esbuild';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {buildPage, define} from './page.ts';

const root = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
const dist = path.join(root, 'dist');
const page = path.join(dist, 'renderer');
fs.rmSync(dist, {recursive: true, force: true});
fs.mkdirSync(page, {recursive: true});
const node: esbuild.BuildOptions = {
  bundle: true,
  platform: 'node',
  format: 'cjs',
  target: 'node22',
  external: ['electron'],
  logLevel: 'warning',
  define,
};
await esbuild.build({...node, entryPoints: [path.join(root, 'electron/main.ts')], outfile: path.join(dist, 'main.cjs')});
await esbuild.build({...node, entryPoints: [path.join(root, 'electron/preload.ts')], outfile: path.join(dist, 'preload.cjs')});
await esbuild.build({...node, entryPoints: [path.join(root, 'electron/app-preload.ts')], outfile: path.join(dist, 'app-preload.cjs')});
await esbuild.build({
  ...node,
  entryPoints: [path.join(root, 'electron/remote-preload.ts')],
  outfile: path.join(dist, 'remote-preload.cjs'),
});
await buildPage(
  {
    entry: 'main.tsx',
    out: page,
    title: 'Paperboat Launcher',
    policy: "default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; font-src 'self' data:",
  },
  {watch: process.argv.includes('--watch')},
);
