// The build of the Launcher's page: its bundle, css and fonts, the app marks and index.html. Built for the Launcher's own
// window (build.ts, from src/main.tsx) and for a shared hub's page in a browser (buildWebPage, from src/web.tsx).
import * as esbuild from 'esbuild';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {guidePages} from '@paperboatlab/ui/guide-pages';

const root = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
const kit = path.dirname(fileURLToPath(import.meta.resolve('@paperboatlab/ui/tokens.css')));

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
export const define = {PAPERBOAT_VERSION: JSON.stringify(version), __DOCS__: JSON.stringify(docs), __GUIDE__: JSON.stringify(guide)};

interface Page {
  /** The page's script, under src/. */
  entry: string;
  /** The folder it is built into. */
  out: string;
  title: string;
  /** Its Content-Security-Policy. */
  policy: string;
}

export async function buildPage({entry, out, title, policy}: Page, {watch = false, sourcemap = true, desktop = true} = {}) {
  fs.mkdirSync(out, {recursive: true});
  // the marks a desktop's menus and windows take are of no use to a page in a browser
  fs.cpSync(path.join(kit, 'marks'), path.join(out, 'marks'), {
    recursive: true,
    filter: from => desktop || !/\.icns$|[/\\]desktop$/.test(from),
  });
  fs.writeFileSync(
    path.join(out, 'index.html'),
    `<!doctype html>
<html lang="en" data-app="paperboat">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta http-equiv="Content-Security-Policy" content="${policy}">
<title>${title}</title>
<link rel="icon" type="image/svg+xml" sizes="16x16" href="marks/paperboat/favicon-16.svg">
<link rel="icon" type="image/svg+xml" sizes="24x24" href="marks/paperboat/favicon-24.svg">
<link rel="stylesheet" href="main.css">
</head>
<body><div id="root"></div><script type="module" src="main.js"></script></body>
</html>
`,
  );
  const options: esbuild.BuildOptions = {
    entryPoints: [{in: path.join(root, 'src', entry), out: 'main'}],
    bundle: true,
    format: 'esm',
    outdir: out,
    jsx: 'automatic',
    target: 'es2022',
    define,
    minify: !watch && !process.env.PB_DEBUG,
    sourcemap,
    loader: {'.woff2': 'file', '.woff': 'file', '.ttf': 'file'},
    assetNames: 'fonts/[name]-[hash]',
    logLevel: 'warning',
  };
  if (watch) await (await esbuild.context(options)).watch();
  else await esbuild.build(options);
}

/** A shared hub's page in a browser, as the gateway serves it at the hub's address: the Launcher's page with that hub. */
export const buildWebPage = (out: string) =>
  buildPage(
    {
      entry: 'web.tsx',
      out,
      title: 'Paperboat',
      policy:
        "default-src 'self'; script-src 'self'; object-src 'none'; base-uri 'none'; form-action 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; font-src 'self' data:",
    },
    {sourcemap: false, desktop: false},
  );
