// The pill on an app's card while a command works on the app, on Electron against the real CLI (build/paperboat) behind
// a stand-in for `app update` and `app open`, which prints the CLI's lines one at a time, one with a long address in it. The pill says
// the step in a few words, stays inside its card at any width, and its tooltip has the whole line.

import {_electron as electron, expect, test, type ElectronApplication, type Page} from '@playwright/test';
import {createHash} from 'node:crypto';
import {chmodSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {execFileSync} from 'node:child_process';
import {closeLauncher, removeHome, tempHome} from './home.ts';

const here = new URL('.', import.meta.url).pathname;
const bin = process.env.PAPERBOAT_BIN || join(here, '../../../build/paperboat');
const home = tempHome('pb-pill-');
const data = join(home, 'data'),
  rel = join(home, 'rel'),
  gh = join(home, 'github'),
  counting = join(home, 'counting'), // made: the stand-in goes on to the next line
  more = join(home, 'more'),
  done = join(home, 'done'),
  finished = join(home, 'finished');
const env = {
  ...process.env,
  PAPERBOAT_HOME: home,
  PAPERBOAT_RUNTIME_DIR: join(home, 'run'),
  PAPERBOAT_DATA_DIR: data,
  PAPERBOAT_BACKENDS: 'native',
  PAPERBOAT_GITHUB_API: `file://${gh}`,
  PAPERBOAT_TEST_PLATFORM: 'linux-x86_64', // its releases' plain-named archives are Linux x86_64's (pb#415)
};
const cli = (...args: string[]) => execFileSync(bin, args, {env, timeout: 60_000}).toString();
test.describe.configure({mode: 'serial'});
let app: ElectronApplication;
let page: Page;

const address = 'https://github.com/paperboat-test/a-package-with-a-very-long-name-of-its-own.git';

// a GitHub release of Demo: its tarball (one top folder, an app.toml and a server) and the release's entry
function release(version: string) {
  const top = `demo-${version}`,
    dir = join(rel, top);
  mkdirSync(join(dir, 'bin'), {recursive: true});
  writeFileSync(
    join(dir, 'app.toml'),
    `name = "demo"\nlabel = "Demo"\ndescription = "Demo, with an update to install"\nlaunch = "bin/serve"\nport = 30491\n`,
  );
  writeFileSync(join(dir, 'bin/serve'), '#!/bin/sh\nexec python3 -m http.server "$3" --bind 127.0.0.1 --directory "$1"\n');
  chmodSync(join(dir, 'bin/serve'), 0o755);
  const file = join(rel, `${top}.tar.gz`);
  execFileSync('tar', ['czf', file, '-C', rel, top]);
  const digest = `sha256:${createHash('sha256').update(readFileSync(file)).digest('hex')}`;
  return {
    tag_name: `v${version}`,
    name: version,
    prerelease: false,
    html_url: `https://example.org/v${version}`,
    assets: [{name: `${top}.tar.gz`, browser_download_url: `file://${file}`, digest, size: 1}],
  };
}
const releases = (list: object[]) => {
  mkdirSync(join(gh, 'repos/x/demo'), {recursive: true});
  writeFileSync(join(gh, 'repos/x/demo/releases'), JSON.stringify(list));
};

test.beforeAll(async () => {
  mkdirSync(data, {recursive: true});
  writeFileSync(
    join(data, 'apps.toml'),
    '[[apps]]\nname = "demo"\nlabel = "Demo"\ndescription = "Demo, with an update to install"\nrepo = "x/demo"\nlaunch = "bin/serve"\nport = 30491\n',
  );
  // Paperboat with no release: the Launcher's own check asks for it
  mkdirSync(join(gh, 'repos/paperboatlab/paperboat'), {recursive: true});
  writeFileSync(join(gh, 'repos/paperboatlab/paperboat/releases'), '[]');
  const old = release('0.5.1');
  releases([old]);
  cli('app', 'install', 'demo');
  releases([release('0.6.0'), old]);
  execFileSync('rm', ['-rf', join(home, 'cache/releases')]);
  writeFileSync(
    join(home, 'paperboat'),
    `#!/bin/sh
next() { while [ ! -f "$1" ]; do sleep 0.1; done; }
case " $* " in
  *" app update demo "*)
    echo 'checking ${address} against your packages (julia)…' >&2
    next '${counting}'
    echo 'downloading demo-0.6.0.tar.gz: 1.2 of 45.0 MB' >&2
    next '${more}'
    echo 'downloading demo-0.6.0.tar.gz: 12.3 of 45.0 MB' >&2
    next '${done}'
    exit 0 ;;
  *" app open demo "*)
    echo 'Finishing the update of Demo…' >&2
    next '${finished}'
    echo 'paperboat: nothing to open here' >&2
    exit 1 ;;
esac
exec '${bin}' "$@"
`,
  );
  chmodSync(join(home, 'paperboat'), 0o755);
  app = await electron.launch({
    args: [join(here, '..'), ...(process.env.CI ? ['--no-sandbox', '--disable-gpu'] : [])],
    env: {...env, PAPERBOAT_BIN: join(home, 'paperboat'), XDG_DATA_HOME: join(home, 'xdg')},
  });
  page = await app.firstWindow();
  await page.setViewportSize({width: 1400, height: 700});
});

test.afterAll(async () => {
  for (const f of [counting, more, done, finished]) writeFileSync(f, ''); // the stand-in ends whatever the tests did
  await closeLauncher(app);
  try {
    cli('daemon', 'stop');
  } catch {}
  removeHome(home);
});

const card = () => page.locator('.acard.app-demo');
const pill = () => card().locator('.pill');

/** How far the pill goes past the card's padding on the right, and its own box. */
async function place(width: number) {
  await page.setViewportSize({width, height: 700});
  return card().evaluate(el => {
    const box = el.getBoundingClientRect(),
      pill = el.querySelector('.pill')!.getBoundingClientRect(),
      mark = el.querySelector('.ahead > :first-child')!.getBoundingClientRect();
    return {
      past: pill.right - (box.right - parseFloat(getComputedStyle(el).paddingRight)),
      left: pill.left - mark.right,
      mark: mark.width,
      width: pill.width,
      height: pill.height,
    };
  });
}

test('a line with a long address is said as its step, inside the card, the whole line on the pointer', async () => {
  await card().getByRole('button', {name: 'Update', exact: true}).click();
  await expect(pill()).toHaveText('checking');
  await expect(pill()).toHaveAttribute('title', `checking ${address} against your packages (julia)…`);
  await expect(card()).not.toContainText('https');
  for (const width of [900, 1400]) {
    const at = await place(width);
    expect(at.past, `${width} px`).toBeLessThanOrEqual(0.5);
    expect(at.left, `${width} px`).toBeGreaterThanOrEqual(0);
    expect(at.mark, `${width} px`).toBe(56);
    expect(at.height, `${width} px`).toBe(24);
  }
});

test('a count stays inside the card and does not change the pill’s width', async () => {
  writeFileSync(counting, '');
  await expect(pill()).toContainText('downloading 1.2 of 45.0 MB');
  const before = [await place(900), await place(1400)];
  writeFileSync(more, '');
  await expect(pill()).toContainText('downloading 12.3 of 45.0 MB');
  const after = [await place(900), await place(1400)];
  for (const [i, at] of after.entries()) {
    expect(at.past).toBeLessThanOrEqual(0.5);
    expect(at.width).toBe(before[i].width);
  }
  writeFileSync(done, '');
});

test('opening an app that first finishes a cut update says so, on the card and under the toast', async () => {
  await expect(pill()).toHaveCount(0);
  await card().getByRole('button', {name: 'Open', exact: true}).click();
  await expect(pill()).toHaveText('finishing the update of Demo');
  const starting = page.locator('.toast').filter({hasText: 'Starting Demo'});
  await expect(starting).toContainText('Finishing the update of Demo…');
  writeFileSync(finished, '');
  await expect(starting).toHaveCount(0);
});
