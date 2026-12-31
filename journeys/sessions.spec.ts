// What an app starts belongs to its session and ends with its last window (docs/control.md, What runs), the same for
// the four apps: a window with something running in it, a reload and one of two windows closing, the last one closing,
// two folders, one folder three times, the server killed and the Launcher itself killed. After each, paperboatd's list,
// the processes and the Launcher say the same.
import {cpSync, mkdirSync, readdirSync, readFileSync, rmSync, writeFileSync} from 'node:fs';
import net from 'node:net';
import {join} from 'node:path';
import type {ElectronApplication, Page} from '@playwright/test';
import {
  type App,
  atMost,
  browserLog,
  env,
  examples,
  expect,
  home,
  label,
  openWindow,
  root,
  sh,
  stopAll,
  test,
  versionOf,
  windowAt,
} from './lib.ts';

/** The apps whose servers don't hold their session yet: the pull request that makes one hold takes it off here. */
const NOT_YET: App[] = ['julix', 'malachite', 'articula'];

const app = () => test.info().project.metadata.app as App;

test.beforeEach(() => {
  test.setTimeout(900_000);
  test.skip(NOT_YET.includes(app()), `${label(app())} doesn't hold its session yet`);
  // a release's journeys run against the newest releases of the others, which may be from before the list
  test.skip(atMost(versionOf('paperboat'), '0.20.999'), 'Paperboat 0.20 and before keep no list of what runs');
  test.skip(app() === 'simplicial' && atMost(versionOf('simplicial'), '0.18.999'), 'Simplicial 0.18 and before hold nothing');
});

test.afterEach(async ({launcher}) => {
  for (const w of launcher.windows()) if (/^https?:/.test(w.url())) await w.close().catch(() => {});
  await stopAll();
});

type Entry = {port: number; pid: number; app?: string; state?: string; windows?: number; dir?: string};

/** paperboatd's list, as the Launcher reads it. */
function list(op: 'session.list' | 'station.list') {
  return new Promise<Entry[]>((done, no) => {
    const socket = net.connect(join(env.PAPERBOAT_RUNTIME_DIR, 'control.sock'));
    let said = '';
    socket.on('error', no);
    socket.on('connect', () => socket.write(`${JSON.stringify({id: 1, op, args: {}})}\n`));
    socket.on('data', d => {
      said += d;
      for (const line of said.split('\n').slice(0, -1)) {
        const answer = JSON.parse(line);
        if (answer.id !== 1) continue;
        socket.destroy();
        if (answer.ok) done(answer.result);
        else no(new Error(`${op}: ${answer.error}`));
      }
    });
  });
}

const running = async () => (await list('station.list')).filter(s => s.state === 'running');

/** Whether `pid` still runs (a process that has ended and is not yet reaped does not). */
function alive(pid: number) {
  try {
    return !/^State:\s+Z/m.test(readFileSync(`/proc/${pid}/status`, 'utf8'));
  } catch {
    return false;
  }
}

/** The processes of this run that a session started: each carries the mark of one. */
function marked() {
  const mark = `PAPERBOAT_OWNED=${env.PAPERBOAT_RUNTIME_DIR}`;
  return readdirSync('/proc')
    .filter(p => /^\d+$/.test(p))
    .map(Number)
    .filter(pid => {
      try {
        return readFileSync(`/proc/${pid}/environ`, 'utf8').split('\0').includes(mark) && alive(pid);
      } catch {
        return false;
      }
    });
}

/** Every process on the list and every one a session started, to see them all gone later. */
async function processes() {
  const listed = [...(await list('session.list')), ...(await list('station.list'))].map(e => e.pid);
  return [...new Set([...listed, ...marked()])];
}

/** What runs and goes on running: not a command that is over in a moment. */
async function steady() {
  const first = await processes();
  await new Promise(done => setTimeout(done, 5_000));
  return (await processes()).filter(pid => first.includes(pid));
}

/** The Launcher's Apps page says the same: a row for each of `count` sessions, or that nothing is running. */
async function launcherShows(launcher: ElectronApplication, count: number) {
  const page = home(launcher);
  await page.bringToFront();
  await page.keyboard.press('Alt+1');
  const card = page.locator('.detail-card').filter({hasText: 'Active sessions'});
  // it reads its list again every 30 s: a session that ends is no event (paperboat#172)
  await expect(card.locator('tbody tr')).toHaveCount(count, {timeout: 45_000});
  if (!count) await expect(card).toContainText('Nothing is running.');
}

/** Nothing of an app runs: none on the list or in the Launcher (unless it is the Launcher that went), none of `pids` or
 *  of a session's processes, and no record of one in a file. */
async function nothingRuns(pids: number[], launcher?: ElectronApplication) {
  await expect
    .poll(
      async () => ({
        sessions: (await list('session.list')).length,
        stations: (await list('station.list')).length,
        processes: [...new Set([...pids.filter(alive), ...marked()])],
        records: readdirSync(env.PAPERBOAT_RUNTIME_DIR).filter(f => /^(station|start)-.*\.json$/.test(f)),
      }),
      {timeout: 30_000},
    )
    .toEqual({sessions: 0, stations: 0, processes: [], records: []});
  if (launcher) await launcherShows(launcher, 0);
}

/** For each app, the files of its folder and what a person starts in its window. `had`: the stations that ran already. */
const STARTS: Record<App, {files: (dir: string) => void; start: (page: Page, had: number) => Promise<void>}> = {
  // the window's scratchpad and the folder's station, its own started by its button where the page says it waits
  simplicial: {
    files: dir => cpSync(join(examples, 'simplicial/01-smart-thermostat-python'), dir, {recursive: true}),
    async start(page, had) {
      const start = page.getByRole('button', {name: 'Start station'}).first();
      await expect
        .poll(
          async () => {
            if (await start.isVisible()) await start.click().catch(() => {}); // the note went as it was pressed
            return (await running()).length;
          },
          {timeout: 600_000, intervals: [1000]},
        )
        .toBeGreaterThanOrEqual(had + 2);
    },
  },
  // a script's run: the folder's Julia session
  julix: {
    files: dir => writeFileSync(join(dir, 'run.jl'), 'x = 40 + 2\nprintln("julix says $x")\n'),
    async start(page) {
      await page.getByRole('treeitem', {name: 'run.jl'}).click();
      await page.locator('.cm-content').first().waitFor();
      await page.keyboard.press('F5');
      await expect(page.getByText('julix says 42')).toBeVisible({timeout: 600_000});
    },
  },
  // a cell's run: the note's Python kernel
  malachite: {
    files: dir => writeFileSync(join(dir, 'cell.md'), '# A cell\n\n```python\nprint("python says", 40 + 2)\n```\n'),
    async start(page) {
      const file = page.getByRole('treeitem', {name: /cell\.md/});
      const hub = page.getByRole('button', {name: 'Make it a hub'}); // a plain folder is made one first
      await hub.or(file).first().waitFor();
      if (await hub.count()) await hub.click();
      await file.click();
      const note = page.getByRole('textbox', {name: /Markdown|the note/});
      await note.getByRole('button', {name: 'Run', exact: true}).first().click();
      await expect(note.getByText('python says 42', {exact: true})).toBeVisible({timeout: 600_000});
    },
  },
  // a model's Check: the compiler the window keeps
  articula: {
    files: dir => cpSync(join(examples, 'modelica/01-decay/Decay.mo'), join(dir, 'Decay.mo')),
    async start(page) {
      await expect(async () => {
        await page.getByRole('treeitem').filter({hasText: 'Decay'}).first().dblclick();
        await expect(page.getByText('No model open')).toHaveCount(0, {timeout: 3_000});
      }).toPass({timeout: 120_000});
      await page.getByRole('button', {name: 'Check', exact: true}).click();
      await expect(page.getByLabel('Equation and unknown balance')).toContainText('1 / 1', {timeout: 300_000});
    },
  },
};

/** A folder of the run's own with the app's files. */
function folder(name: string) {
  const dir = join(root, 'work', 'sessions', app(), name);
  rmSync(dir, {recursive: true, force: true});
  mkdirSync(dir, {recursive: true});
  STARTS[app()].files(dir);
  return dir;
}

/** A window of the app on `dir`, as `paperboat app open <app> <dir>` opens it, with something running in it. */
async function opened(launcher: ElectronApplication, dir: string) {
  const since = browserLog().length,
    old = new Set(launcher.windows()),
    had = (await running()).length;
  sh(['app', 'open', app(), dir], 120_000);
  const {page} = await windowAt(launcher, /127\.0\.0\.1:\d+/, {since, title: label(app()), timeout: 60_000, old});
  await STARTS[app()].start(page, had);
  return page;
}

/** Past the time a session is given after its last window has gone. */
const grace = () => new Promise(done => setTimeout(done, 25_000));

test('a reload and one of two windows closing end nothing; the last one closing ends all', async ({launcher}) => {
  const page = await opened(launcher, folder('one'));
  const before = await steady();
  await launcherShows(launcher, 1);
  await page.reload();
  const second = await openWindow(launcher, page.url(), label(app()));
  await page.close();
  await grace();
  expect(before.filter(pid => !alive(pid))).toEqual([]);
  expect((await list('session.list')).map(s => s.windows)).toEqual([1]);
  await second.close();
  await nothingRuns(before, launcher);
});

test('two folders are two sessions, and closing one leaves the other', async ({launcher}) => {
  const one = await opened(launcher, folder('left'));
  const ofOne = await steady();
  const mine = (await running()).length;
  const two = await opened(launcher, folder('right'));
  const ofTwo = (await steady()).filter(pid => !ofOne.includes(pid));
  const both = (await running()).length;
  await launcherShows(launcher, 2);
  await one.close();
  await grace();
  expect(ofTwo.filter(pid => !alive(pid))).toEqual([]);
  expect((await list('session.list')).length).toBe(1);
  expect((await running()).length).toBe(both - mine);
  await launcherShows(launcher, 1);
  await two.close();
  await nothingRuns([...ofOne, ...ofTwo], launcher);
});

test('one folder opened three times leaves nothing behind', async ({launcher}) => {
  const dir = folder('thrice');
  for (let i = 0; i < 3; i++) {
    const page = await opened(launcher, dir);
    const before = await steady();
    await page.close();
    await nothingRuns(before, launcher);
  }
});

test('a killed server leaves nothing running', async ({launcher}) => {
  const page = await opened(launcher, folder('killed'));
  if (app() === 'simplicial') {
    // a station killed on its own only leaves the list
    const [first] = await running();
    process.kill(first!.pid, 'SIGKILL');
    await expect.poll(async () => (await running()).map(s => s.pid)).not.toContain(first!.pid);
    expect((await list('session.list')).length, 'the server stays').toBe(1);
  }
  const before = await steady();
  const [server] = await list('session.list');
  process.kill(server!.pid, 'SIGKILL');
  await nothingRuns(before, launcher);
  await page.close();
});

// The last one: it ends the Launcher this file's journeys share.
test('a killed Launcher leaves nothing running', async ({launcher}) => {
  await opened(launcher, folder('launcher'));
  const before = await steady();
  launcher.process().kill('SIGKILL');
  await nothingRuns(before);
});
