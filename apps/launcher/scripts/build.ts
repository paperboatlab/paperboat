// Builds dist/: main.cjs, preload.cjs, app-preload.cjs and remote-preload.cjs (Electron's main process, the Launcher page's door, an app
// window's door, a remote hub's) and renderer/
// (the page: bundle, css, fonts, the app marks, index.html). `--watch` rebuilds the page on change.
import * as esbuild from 'esbuild';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {guidePages} from '@paperboatlab/ui/guide-pages';

const root = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
const dist = path.join(root, 'dist');
const page = path.join(dist, 'renderer');
const kit = path.dirname(fileURLToPath(import.meta.resolve('@paperboatlab/ui/tokens.css')));
fs.rmSync(dist, {recursive: true, force: true});
fs.mkdirSync(page, {recursive: true});
fs.cpSync(path.join(kit, 'marks'), path.join(page, 'marks'), {recursive: true});
fs.writeFileSync(
  path.join(page, 'index.html'),
  `<!doctype html>
<html lang="en" data-app="paperboat">
<head>
<meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; font-src 'self' data:">
<title>Paperboat Launcher</title>
<link rel="icon" type="image/svg+xml" sizes="16x16" href="marks/paperboat/favicon-16.svg">
<link rel="icon" type="image/svg+xml" sizes="24x24" href="marks/paperboat/favicon-24.svg">
<link rel="stylesheet" href="main.css">
</head>
<body><div id="root"></div><script type="module" src="main.js"></script></body>
</html>
`,
);
// the Launcher's version, as the CLI's (CMakeLists.txt): package.json's, then -$PAPERBOAT_PRERELEASE (dev unless a tag's
// build sets it: beta.21 for v0.2.0-beta.21, empty for v0.2.0); --version and About say it
const pre = process.env.PAPERBOAT_PRERELEASE ?? 'dev';
const version = JSON.parse(fs.readFileSync(path.join(root, 'package.json'), 'utf8')).version + (pre ? `-${pre}` : '');
// the docs F1 and Learn more open (src/docs.ts): a release's own (no prerelease), else next, main's docs
const docs = pre ? 'next' : JSON.parse(fs.readFileSync(path.join(root, 'package.json'), 'utf8')).version;
// the pages of the guide, for Ctrl K; not its start page nor apps/, a few lines on what each app's own guide says, nor what
// the docs leave out (docs/.paperboat/hub.toml)
const guide = guidePages(path.join(root, '../../docs')).filter(p =>
  /^((guides|workflows|tutorials|concepts|reference|develop)\/|(getting-started|with-other-apps|troubleshooting|release-notes)$)/.test(
    p.page,
  ),
);
const define = {PAPERBOAT_VERSION: JSON.stringify(version), __DOCS__: JSON.stringify(docs), __GUIDE__: JSON.stringify(guide)};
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
const renderer: esbuild.BuildOptions = {
  entryPoints: [path.join(root, 'src/main.tsx')],
  bundle: true,
  format: 'esm',
  outdir: page,
  jsx: 'automatic',
  target: 'es2022',
  define,
  minify: !process.argv.includes('--watch') && !process.env.PB_DEBUG,
  sourcemap: true,
  loader: {'.woff2': 'file', '.woff': 'file', '.ttf': 'file'},
  assetNames: 'fonts/[name]-[hash]',
  logLevel: 'warning',
};
if (process.argv.includes('--watch')) await (await esbuild.context(renderer)).watch();
else await esbuild.build(renderer);
