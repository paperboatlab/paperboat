// What every journey shares: the installed Paperboat's environment, the Launcher driven by Playwright, an app's
// window opened the way a user opens it, a screenshot per journey, and expected failures tied to their issue.
import {_electron as electron, test as base, expect, type ElectronApplication, type Page, type TestInfo} from '@playwright/test';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {existsSync, readdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import {homedir} from 'node:os';
import {join, resolve} from 'node:path';
import {check, MARK, ours} from './owned.ts';

export const APPS = ['simplicial', 'julix', 'malachite', 'articula'] as const;
export type App = (typeof APPS)[number];
export const here = new URL('.', import.meta.url).pathname;
/** The examples the journeys open (hubs/my-hub, julix/03-julixplot, modelica/01-decay): a paperboat-examples checkout,
 *  until each group is in its app's repository (P9 stage 2). JOURNEYS_EXAMPLES, else one beside this paperboat checkout. */
export const examples = resolve(process.env.JOURNEYS_EXAMPLES || join(here, '../../paperboat-examples'));
/** The release's files: paperboat's rpms and the apps' tarballs (fetch.sh, or the release job's artifacts). */
export const dist = resolve(process.env.JOURNEYS_DIST || join(here, '.run/dist'));
/** Everything a run writes; wiped when it starts. Outside this checkout (a folder in the examples is read-only to
 *  the apps, so Copy would refuse it) and off /tmp (a shared tmpfs on some desktops). */
export const root = resolve(
  process.env.JOURNEYS_ROOT || join(process.env.XDG_CACHE_HOME || join(homedir(), '.cache'), 'paperboat-journeys'),
);
/** The runtimes' package folders (<home>/state/deps: Julia's depot per folder, precompiled), kept between runs: a
 *  folder's first Julia session otherwise installs JulixPlot from its Manifest, minutes of network and compiling. */
export const deps = resolve(process.env.JOURNEYS_DEPS || `${root}-deps`);
/** Whether this run started with those folders (setup.ts): a cold run gets the first-install budgets. */
export const warm = () => existsSync(join(root, 'warm'));
/** podman's runtime dir (its pause process, netns, exits): the run's own, on the user's runtime tmpfs where podman
 *  can make network namespaces (not under ~/.cache: SELinux refuses them there), or in the run without one. */
const uid = process.getuid?.() ?? 0;
export const runtimeDir = resolve(
  process.env.JOURNEYS_RUNTIME_DIR ||
    (existsSync(`/run/user/${uid}`)
      ? `/run/user/${uid}/paperboat-journeys-${createHash('sha256').update(root).digest('hex').slice(0, 8)}`
      : join(root, 'xdg/run')),
);
/** Where the rpms' files go: / in CI (as rpm puts them, /opt/paperboat-launcher too), else a folder of the run's.
 *  Their scriptlets don't run, so there is no /usr/bin/paperboat-launcher link: the state the Launcher's own
 *  update leaves a desktop in (paperboat#98), where the CLI must still find the Launcher. */
export const prefix = resolve(process.env.JOURNEYS_PREFIX || join(root, 'pkg'));
export const bin = join(prefix, 'usr/bin/paperboat');
export const launcherBin = join(prefix, 'opt/paperboat-launcher/paperboat-launcher');

export const env: Record<string, string> = {
  ...(process.env as Record<string, string>),
  PATH: `${join(root, 'bin')}:${join(prefix, 'usr/bin')}:${process.env.PATH}`,
  HOME: join(root, 'work'), // a user's home: the Launcher's dialogs, Julia's and npm's caches
  PAPERBOAT_HOME: join(root, 'home'),
  PAPERBOAT_RUNTIME_DIR: join(root, 'run'),
  PAPERBOAT_GITHUB_API: `file://${join(root, 'github')}`,
  PAPERBOAT_EXAMPLES_DIR: examples, // the paperboat-examples checkout: the examples a user would fetch, without the network
  PAPERBOAT_BACKENDS: process.env.PAPERBOAT_BACKENDS || 'podman',
  PAPERBOAT_UPDATE_SYSTEM: 'rpm x86_64 cli devel launcher', // installed from the rpms, as a Fedora user has it
  PAPERBOAT_UPDATE_RUNNER: join(root, 'bin/installer'), // the installer, stubbed: Update now never installs anything
  XDG_DATA_HOME: join(root, 'xdg/data'),
  XDG_CONFIG_HOME: join(root, 'xdg/config'), // podman's storage.conf and containers.conf: the run's (setup.ts)
  XDG_STATE_HOME: join(root, 'xdg/state'),
  XDG_RUNTIME_DIR: runtimeDir, // podman's tmp dir (its pause process, netns, exits, persist): the run's own
};
for (const k of ['WAYLAND_DISPLAY', 'XDG_SESSION_TYPE', 'ELECTRON_OZONE_PLATFORM_HINT', 'GITHUB_TOKEN', 'GH_TOKEN']) delete env[k];
// podman's config is the run's own (XDG_CONFIG_HOME), not one these name: another store, or a podman service's
for (const k of [
  'CONTAINERS_STORAGE_CONF',
  'CONTAINERS_CONF',
  'CONTAINERS_CONF_OVERRIDE',
  'CONTAINER_HOST',
  'CONTAINER_CONNECTION',
  'DOCKER_HOST',
  'PAPERBOAT_LAUNCHER_SOCKET',
])
  delete env[k];

// Never the user's own: every folder the run writes or wipes must be a run's own (owned.ts). An existing JOURNEYS_ROOT,
// runtime dir or JOURNEYS_DEPS without a run's marker is refused before anything runs, and nothing is ever deleted
// but a marked folder.
for (const [dir, what] of [
  [root, 'JOURNEYS_ROOT'],
  [runtimeDir, 'runtime dir'],
  [deps, 'JOURNEYS_DEPS'],
] as const) {
  check(dir, what);
  if (existsSync(dir) && !ours(dir))
    throw new Error(`refusing: ${what} ${dir} exists and isn't a journeys run's (no ${MARK}); choose a new path or remove it yourself`);
}

/** WebGL without a GPU (Xvfb, a CI runner): Chromium's software renderer, as on a machine with no usable GPU. Simplicial's
 *  pages draw with WebGL; with --disable-gpu they would have none. */
const gl = ['--use-angle=swiftshader', '--enable-unsafe-swiftshader'];

/** The installed CLI, as a user types it, always with the run's environment (its own socket, never the user's). */
export function sh(argv: string[], timeout = 120_000): string {
  return execFileSync(bin, argv, {env, timeout, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe']});
}
export const json = <T = any>(argv: string[], timeout?: number): T => JSON.parse(sh([...argv, '--json'], timeout));
export const browserLog = () => (existsSync(join(root, 'browser.log')) ? readFileSync(join(root, 'browser.log'), 'utf8') : '');
export const installed = (): Record<string, string> => JSON.parse(readFileSync(join(root, 'apps.json'), 'utf8'));

/** Is `a` older than or the same as `b`? Versions as the releases name them: 0.1.0-beta.13 < 0.1.0-beta.14 < 0.1.0. */
export function atMost(a: string, b: string) {
  const parts = (v: string) => {
    const [n, pre] = v.split('-', 2);
    return {n: n.split('.').map(Number), pre: pre?.split('.') ?? []};
  };
  const x = parts(a),
    y = parts(b);
  for (let i = 0; i < 3; i++) if (x.n[i] !== y.n[i]) return x.n[i] < y.n[i];
  if (!x.pre.length || !y.pre.length) return !x.pre.length ? !y.pre.length : true; // a release is newer than its betas
  for (let i = 0; i < Math.max(x.pre.length, y.pre.length); i++) {
    const p = x.pre[i],
      q = y.pre[i];
    if (p === q) continue;
    if (p === undefined || q === undefined) return p === undefined;
    return /^\d+$/.test(p) && /^\d+$/.test(q) ? Number(p) < Number(q) : p < q;
  }
  return true;
}
/** The version installed: an app's, or paperboat's own. */
export const versionOf = (what: App | 'paperboat') =>
  what === 'paperboat'
    ? sh(['--version'])
        .trim()
        .replace(/^paperboat /, '')
    : (installed()[what] ?? '');

/** A known bug in the releases up to `upTo` (e.g. {simplicial: '0.1.0-beta.13'}): called just before the step that
 *  shows it, the journey must fail there on those builds. A newer build must pass, so a release that carries the fix
 *  is never held back by the mark. Without `upTo` (not fixed anywhere yet) it applies to every build. */
export function knownBug(issue: string, why: string, upTo?: Partial<Record<App | 'paperboat', string>>) {
  const [what, last] = Object.entries(upTo ?? {})[0] ?? [];
  if (what && !atMost(versionOf(what as App), last!)) return;
  test.fail(true, `${issue}${what ? ` (${what} ≤ ${last})` : ''}: ${why}`);
}

/** Waits until the page has heard that what it wrote is saved. A file is on disk a moment before its page knows, and a
 *  reload or a close in that moment is asked about: the window then waits for an answer. */
export async function heardSaved(page: Page) {
  await expect
    .poll(() => page.evaluate(() => !dispatchEvent(new Event('beforeunload', {cancelable: true}))), {
      message: 'the page says nothing is left unsaved',
    })
    .toBe(false);
}

export async function shot(page: Page, info: TestInfo, name = 'end') {
  const slug = `${info.project.name}-${info.titlePath
    .at(-1)!
    .replace(/[^\w]+/g, '-')
    .slice(0, 60)}-${name}`.toLowerCase();
  const path = join(here, 'shots', `${slug}.png`);
  if (
    await page.screenshot({path}).then(
      () => true,
      () => false,
    )
  )
    await info.attach(name, {path, contentType: 'image/png'});
}

/** What a window's bell says, a line per message: a toast that told why is gone when the picture of a failure is taken. */
async function bell(page: Page) {
  await page.keyboard.press('Escape'); // a menu or a dialog that is open takes the click
  await page.getByRole('button', {name: /^Notifications/}).click({timeout: 5_000});
  const notes = await page.locator('.popover.notifications li').allInnerTexts();
  return notes.map(n => n.replace(/\s*\n\s*/g, ' · ')).join('\n');
}

export const label = (app: App) => app[0].toUpperCase() + app.slice(1);

/** The Launcher's own window. */
export const home = (launcher: ElectronApplication) => launcher.windows().find(w => !/^https?:/.test(w.url()))!;

/** The window at `match` (an app's page) in the Launcher; a page the CLI sent to the browser instead (after `since`, a
 *  length of browser.log) is opened in the Launcher the way a second start does (`--open`), so the journey can go on:
 *  `viaBrowser` says it happened. */
export async function windowAt(
  launcher: ElectronApplication,
  match: RegExp,
  o: {since: number; title: string; timeout?: number; old?: Set<Page>},
): Promise<{page: Page; viaBrowser: boolean}> {
  const {since, title, timeout = 30_000, old = new Set<Page>()} = o;
  const end = Date.now() + timeout;
  while (Date.now() < end) {
    const w = launcher.windows().find(p => !old.has(p) && match.test(p.url()));
    if (w) return {page: await ready(w), viaBrowser: false};
    const sent = browserLog()
      .slice(since)
      .split('\n')
      .findLast(l => match.test(l));
    if (sent) {
      const next = launcher.waitForEvent('window', {predicate: p => match.test(p.url()), timeout: 30_000});
      execFileSync(launcherBin, ['--no-sandbox', ...gl, '--ozone-platform=x11', '--open', sent.trim(), '--title', title], {
        env,
        timeout: 30_000,
      });
      return {page: await ready(await next), viaBrowser: true};
    }
    await new Promise(r => setTimeout(r, 250));
  }
  throw new Error(`no window at ${match} in the Launcher, nor in the browser`);
}
/** Articula 0.5.0's first-run offer of the Modelica Standard Library (articula#294, articula#307): once omc's session
 *  is up, a window asks the server for it, and the offer's scrim takes every pointer and key until it is answered, so
 *  every click after it opens times out. The journeys run without the library, as they always have: "Not now" (or
 *  "Keep mine", where a Modelica of the user's is in the package's way) is answered to the server, which never asks
 *  again. Install and Replace are never clicked. */
const mslOffer = (page: Page) =>
  page
    .getByRole('dialog', {name: /^(Install the|Use the index's) Modelica Standard Library\?$/})
    .getByRole('button', {name: /^(Not now|Keep mine)/}); // the key's name is its label, then its Esc hint: "Not nowEsc"
/** Whether the installed Articula is one that offers the library (0.5.0 and later). None where Articula isn't installed. */
const offersMsl = () => {
  const v = versionOf('articula');
  return !!v && !atMost(v, '0.4.0');
};
/** The answer reached the server: the windows after it are only checked, not waited for. Kept in the run's folder, since
 *  Playwright goes on in a new worker after a failed journey, and the server doesn't ask again there either. */
const mslAnswer = join(root, 'msl-answered');
const mslAnswered = () => existsSync(mslAnswer);
/** Declines the offer for as long as the window is open: a window opened before the answer reached the server asks
 *  for itself, and the offer comes a little after the bar (it waits for omc's session), whenever that is. */
async function declineMsl(page: Page) {
  const no = mslOffer(page);
  for (;;) {
    try {
      await no.waitFor({state: 'visible', timeout: 10 * 60_000});
    } catch {
      return; // the window closed, or went to another page: nothing left to answer
    }
    await no.click({timeout: 5_000}).catch(() => {}); // a click lost to a closing window: looked for again
    writeFileSync(mslAnswer, '');
    await no.waitFor({state: 'hidden', timeout: 5_000}).catch(() => {});
  }
}

async function ready(page: Page) {
  await page.setViewportSize({width: 1280, height: 800});
  const bar = () =>
    page
      .getByRole('banner')
      .first()
      .waitFor({timeout: 60_000}) // the page is up: its bar is drawn
      .catch(e => {
        throw new Error(`the window at ${page.url()} never drew its bar: ${e.message}`);
      });
  await bar();
  await page.bringToFront();
  // a key sent before the window's first frames after the resize is dropped, before any keydown (Ctrl K then never
  // opened the search, up to ~0.5 s after the bar): two frames drawn are the page taking keys. A page that goes on
  // to its next one meanwhile (Simplicial's example) is waited for in that one.
  const drawn = () => page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
  await drawn().catch(async e => {
    if (!/context was destroyed|navigat/i.test(e.message)) throw e;
    await page.waitForLoadState();
    await bar();
    await drawn();
  });
  // An Articula that offers the library: answered from here on, for every window a journey opens
  if (offersMsl()) {
    void declineMsl(page);
    // The first Articula window of a run meets the offer a little after its bar: waited for here, so that it is
    // answered before the journey's first click. No offer in that time (an answer kept from before, a slow omc): the
    // journey goes on, and the offer is declined whenever it comes.
    if (!mslAnswered() && /(^|\s·\s)Articula$/.test(await page.title())) {
      const no = mslOffer(page);
      await no.waitFor({state: 'visible', timeout: 30_000}).catch(() => {});
      await no.waitFor({state: 'hidden', timeout: 5_000}).catch(() => {}); // answered (above), its scrim gone
    }
  }
  return page;
}

/** Simplicial's stations and pages, and Julix's sharing, meet in /tmp/paperboat-runtime and on ports 51301–51312,
 *  for every Paperboat on the machine (simplicial and julix fix the path): the apps of this run's others there (a
 *  desktop's own), or '' when none. */
function foreignApps() {
  const dir = '/tmp/paperboat-runtime';
  if (!existsSync(dir)) return '';
  return readdirSync(dir)
    .filter(f => f.endsWith('.json'))
    .filter(f => {
      try {
        const pid = JSON.parse(readFileSync(join(dir, f), 'utf8')).pid as number;
        return existsSync(`/proc/${pid}`) && !readFileSync(`/proc/${pid}/cmdline`, 'utf8').includes(`${root}/`);
      } catch {
        return false;
      }
    })
    .join(', ');
}

/** A journey that meets other Paperboat apps on this machine (foreignApps): it fails, saying so, unless the run was
 *  told to leave it out (JOURNEYS_SKIP=simplicial,together, never in CI). No skip depends on what else runs. */
export function needsMachineToItself() {
  const others = foreignApps(),
    project = test.info().project.name;
  if (!others) return;
  if (!process.env.CI && (process.env.JOURNEYS_SKIP ?? '').split(',').includes(project))
    test.skip(true, `JOURNEYS_SKIP: other Paperboat apps share /tmp/paperboat-runtime here (${others})`);
  throw new Error(
    `other Paperboat apps share /tmp/paperboat-runtime and the station ports here (${others}): stop them, or set JOURNEYS_SKIP=${project}`,
  );
}

/** The system's folder and file dialogs answer `path` (Playwright can't drive a native dialog). */
export async function pick(launcher: ElectronApplication, path: string) {
  await launcher.evaluate(({dialog}, p) => {
    dialog.showOpenDialog = (async () => ({canceled: false, filePaths: [p]})) as never;
    dialog.showOpenDialogSync = (() => [p]) as never;
  }, path);
}

/** Start page › Open folder…: the folder, in this window or the one the app opens for it. */
/** A file's row in a Files tree, at its `path` in the folder, its folders opened first: the kit's tree starts with them
 *  closed (paperboat-ui#360, in Julix from 0.4.2), so a row inside one isn't there until its folder opens. A tree that
 *  shows them open (an older app) has none to open. A chain of single folders is one row, at its deepest folder's path. */
export async function treeFile(page: Page, path: string) {
  const parts = path.split('/');
  for (let i = 1; i < parts.length; i++) {
    const folder = page.locator(`[role=treeitem][data-path="${parts.slice(0, i).join('/')}"][aria-expanded="false"]`);
    if (await folder.count()) await folder.first().click();
  }
  return page
    .locator(`[role=treeitem][data-path="${path}"]`)
    .or(page.getByRole('treeitem', {name: parts[parts.length - 1]}))
    .first();
}

/** Malachite's Files panel: its "Important files only" filter set to `on`; whether it was on before. Where the build keeps
 *  the command: a key in the panel's head up to Malachite 0.7.1 (a pressed button), and since paperboat-ui#381 in the ⋯
 *  menu ("More in Files"), a checkbox there, with a chip in the head while it is on. Every file shows at first in
 *  Malachite 0.7.2 (malachite#451), the important ones only before and again from malachite#476, where the checkbox is
 *  "All files", the opposite, off at first and with no chip. It is read from the control and clicked only when it
 *  differs, so it works from either start and either build. */
export async function importantFilesOnly(page: Page, on: boolean) {
  const name = 'Important files only';
  const key = page.getByRole('button', {name, exact: true});
  const more = page.getByRole('button', {name: /^More in Files/}); // "…, Important files only is on" while it is
  await key.or(more).first().waitFor();
  if (await key.count()) {
    const was = (await key.getAttribute('aria-pressed')) === 'true';
    if (was !== on) await key.click();
    await expect(key).toHaveAttribute('aria-pressed', String(on));
    return was;
  }
  await more.click();
  const only = page.getByRole('menuitemcheckbox', {name, exact: true});
  const all = page.getByRole('menuitemcheckbox', {name: 'All files', exact: true});
  await only.or(all).first().waitFor();
  const opposite = (await all.count()) > 0; // All files: checked means Important is off
  const item = opposite ? all : only;
  const was = ((await item.getAttribute('aria-checked')) === 'true') !== opposite;
  await (was !== on ? item.click() : page.keyboard.press('Escape')); // a click closes the menu
  await expect(page.getByRole('menu')).toHaveCount(0);
  return was;
}

export async function openFolder(launcher: ElectronApplication, page: Page, dir: string) {
  await pick(launcher, dir);
  const before = new Set(launcher.windows());
  await page.getByRole('button', {name: /^Open folder…/}).click();
  const end = Date.now() + 30_000;
  while (Date.now() < end) {
    const w = launcher.windows().find(p => !before.has(p));
    if (w) return ready(w);
    if (await page.getByRole('tree').count()) return page;
    // Malachite works in hubs: a plain folder is made one, as its dialog offers first
    const hub = page.getByRole('button', {name: 'Make it a hub'});
    if (await hub.count()) await hub.click();
    await page.waitForTimeout(250);
  }
  throw new Error(`${dir} did not open`);
}

/** A Malachite window on a folder that may or may not be a hub to it: the hub's tree, or, where the folder's hub settings are
 *  in the other generation's folder (`.malachite/` up to Malachite 0.13, `.paperboat/` from 0.14: a copy of an example has
 *  the examples checkout's), the dialog that offers to make it one, answered as openFolder answers it. Either way the tree
 *  is what comes next. */
export async function hubOrOffer(page: Page) {
  const offer = page.getByRole('button', {name: 'Make it a hub'});
  await page.getByRole('tree').or(offer).first().waitFor({timeout: 60_000});
  if (await offer.count()) await offer.click();
}

/** Every app server stopped and gone: an Open right after a window closes gets the dying one (paperboat#99). */
export async function stopAll() {
  for (const a of Object.keys(installed()))
    try {
      sh(['app', 'stop', a]);
    } catch {}
  await expect.poll(() => json<unknown[]>(['session', 'list']).length, {timeout: 30_000}).toBe(0);
}

/** Each project starts as a new user would: no recent files or hubs, no app settings or page storage (the apps share these, so
 *  one project's folders would show on the next one's Start page). Installs, images and package folders stay. */
function freshUser() {
  // launcher/: the Launcher's userData, where every app window keeps its page storage; settings.json: every app's
  // settings (paperboat settings), so one project's Vim keys don't start the next one in Vim
  for (const f of ['recent.json', 'hubs.toml', 'hubs', 'launcher', 'settings.json'])
    rmSync(join(env.PAPERBOAT_HOME, f), {recursive: true, force: true});
  rmSync(join(env.XDG_CONFIG_HOME, 'paperboat'), {recursive: true, force: true});
}

type Fixtures = {launcher: ElectronApplication};
export const test = base.extend<{open: (app: App) => Promise<Page>}, Fixtures>({
  // the Launcher, started as its desktop entry starts it: one per worker, the apps stopped with it
  launcher: [
    async ({}, use) => {
      freshUser();
      const app = await electron.launch({
        executablePath: launcherBin,
        args: ['--no-sandbox', ...gl, '--ozone-platform=x11'],
        env,
        timeout: 60_000,
      });
      await app.firstWindow();
      await use(app);
      await stopAll();
      app.process().kill();
    },
    {scope: 'worker', timeout: 90_000},
  ],
  // an app on its Start page, as a user opens it: Launcher › Apps › Open. Its windows close after the journey.
  open: async ({launcher}, use, info) => {
    await use(async app => {
      const l = home(launcher);
      await l.bringToFront();
      await l.keyboard.press('Alt+1');
      const card = l.getByRole('article').filter({hasText: label(app)});
      const key = card.getByRole('button', {name: 'Open', exact: true});
      await expect(key).toBeVisible({timeout: 30_000});
      // its last session gone from the Launcher's own list too: Open uses that list (paperboat#99). No card may say
      // "running"; at rest it says "installed" up to Paperboat 0.13.1 and has no status at all from 0.14
      await expect(card.getByRole('status').filter({hasText: /running/})).toHaveCount(0, {timeout: 30_000});
      const next = launcher.waitForEvent('window', {timeout: 60_000});
      await key.click();
      const page = await ready(await next);
      return page;
    });
    if (info.status !== info.expectedStatus)
      // every window as it was, and what its bell says, for the report and the log
      for (const [i, w] of launcher.windows().entries()) {
        await shot(w, info, `failed-${i}`);
        const said = await bell(w).catch(() => '');
        if (said) console.log(`${await w.title()}, its messages:\n${said}`);
        if (said) await info.attach(`messages-${i}`, {body: said, contentType: 'text/plain'});
      }
    // the Launcher stops a window's session as it closes (detached): wait for that, or its late stop ends the next
    // server on the same port (paperboat#99)
    const ports = launcher
      .windows()
      .filter(w => w !== home(launcher))
      .map(w => new URL(w.url()).port)
      .filter(Boolean);
    for (const w of launcher.windows()) if (w !== home(launcher)) await w.close().catch(() => {});
    await expect
      .poll(() => json<{port: number}[]>(['session', 'list']).filter(s => ports.includes(String(s.port))).length, {timeout: 15_000})
      .toBe(0)
      .catch(() => {});
    await stopAll();
  },
});
export {expect};

// Malachite's note, as the build draws it: one mode (Blocks, malachite#141), or up to 0.1.7 Read, Live and Edit.
// The journeys take either, so a release of either passes them, whatever order the releases and pins move in.
/** Whether this Malachite is one-mode: its note open, is it drawn by Blocks (`.pm-doc`) rather than CodeMirror? */
export async function oneMode(page: Page) {
  await page.locator('.pm-doc, .note .cm-content').first().waitFor();
  return (await page.locator('.pm-doc').count()) > 0;
}
/** The note's Markdown in CodeMirror: Ctrl K › Edit source in one mode (true), else Live's editor already is (false). */
export async function noteSource(page: Page) {
  if (!(await oneMode(page))) return false;
  await page.keyboard.press('Control+K');
  await page.keyboard.type('Edit source');
  await page.keyboard.press('Enter');
  await page.locator('.note .cm-content').first().waitFor();
  return true;
}
/** Read's whole-note view where the build has one (one mode draws the whole note already). */
export async function readView(page: Page) {
  const read = page.getByRole('radio', {name: 'Read', exact: true});
  if (!(await oneMode(page)) && (await read.count())) await read.click();
}
