// A results file handed to the Launcher (electron/results.ts): which argument is the file, and which installed app it
// opens in: the one that wrote it, a script's in Julix, else the first that views pbr (paperboat#512).
import assert from 'node:assert/strict';
import {mkdtempSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {test} from 'node:test';
import {pathToFileURL} from 'node:url';
import {build} from 'esbuild';

// bundled first: it imports the kit, which node doesn't load as it is (TypeScript in node_modules)
const out = join(mkdtempSync(join(tmpdir(), 'pb-results-')), 'results.mjs');
await build({
  entryPoints: [join(import.meta.dirname, '../electron/results.ts')],
  bundle: true,
  platform: 'node',
  format: 'esm',
  outfile: out,
  logLevel: 'silent',
});
const {pbrArg, resultsApp, withOpen} = (await import(pathToFileURL(out).href)) as typeof import('../electron/results.ts');

test('the .pbr on a command line: a path or a file:// URL, made absolute; never a switch or its value', () => {
  assert.equal(pbrArg(['launcher', 'runs/step.pbr'], '/home/u/lab'), '/home/u/lab/runs/step.pbr');
  assert.equal(pbrArg(['electron', '.', '/home/u/lab/Run 1.PBR']), '/home/u/lab/Run 1.PBR');
  assert.equal(pbrArg(['launcher', 'file:///home/u/lab/runs/step%201.pbr']), '/home/u/lab/runs/step 1.pbr');
  assert.equal(pbrArg(['launcher', '--title', 'x.pbr', '--no-sandbox']), null);
  assert.equal(pbrArg(['launcher', '--open', 'http://127.0.0.1:30473/', 'notes.md']), null);
  assert.equal(pbrArg(['launcher', 'https://example.org/x.pbr']), null, 'a page elsewhere is no file');
});

const apps = [
  {name: 'malachite', label: 'Malachite', views: ['pbr'], installed: {version: '0.6.0'}},
  {name: 'julix', label: 'Julix', views: ['pbr'], installed: {version: '0.4.0'}},
  {name: 'articula', label: 'Articula', views: ['pbr'], installed: null},
  {name: 'simplicial', label: 'Simplicial', views: ['pbr'], installed: {version: '0.4.1'}},
];

test('the app it opens in: the one that wrote it, a script in Julix, else the first installed that views pbr', () => {
  assert.equal(resultsApp('simplicial', apps)?.name, 'simplicial');
  assert.equal(resultsApp('script', apps)?.name, 'julix');
  assert.equal(resultsApp('articula', apps)?.name, 'malachite', 'its app not installed: the first that views it');
  assert.equal(resultsApp(undefined, apps)?.name, 'malachite', 'a manifest not read');
  assert.equal(resultsApp('script', apps.slice(2))?.name, 'simplicial', 'a script, no Julix');
  assert.equal(
    resultsApp(
      'simplicial',
      apps.map(a => ({...a, installed: null})),
    ),
    undefined,
    'none installed',
  );
  assert.equal(resultsApp('paperboat', [{name: 'malachite', label: 'Malachite', installed: {}}]), undefined, 'none views it');
});

test("the app's page with the file to open", () => {
  assert.equal(withOpen('http://127.0.0.1:30471/', 'motor step.pbr'), 'http://127.0.0.1:30471/?open=motor+step.pbr');
  assert.equal(withOpen('http://127.0.0.1:30500/?example=x', 'a.pbr'), 'http://127.0.0.1:30500/?example=x&open=a.pbr');
});
