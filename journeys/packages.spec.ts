// A package of the index and its example station, as a user gets them: the station is the package's .pst, served from
// its WebAssembly module by Paperboat's station host, whose engine may be older than the app (it never connected in
// Simplicial 0.19.0-beta.1). A version of the package is named, so that a later one changes no release's journey.
import {connect} from 'node:net';
import {atMost, browserLog, expect, needsMachineToItself, sh, shot, test, versionOf, windowAt} from './lib.ts';

test.beforeEach(() => needsMachineToItself());

const listening = (port: number) =>
  new Promise<boolean>(done => {
    const socket = connect(port, '127.0.0.1');
    socket.once('connect', () => {
      socket.destroy();
      done(true);
    });
    socket.once('error', () => done(false));
  });

test("a package's example station connects, runs, and ends with its window", async ({launcher}, info) => {
  test.skip(atMost(versionOf('simplicial'), '0.19.0'), 'arduino 0.3.0 needs Simplicial 0.19.1 or newer');
  test.skip(atMost(versionOf('paperboat'), '0.21.0'), 'arduino 0.3.0 needs Paperboat 0.21.1 or newer');
  test.setTimeout(10 * 60_000);
  sh(['package', 'install', 'arduino@0.3.0'], 300_000);
  const since = browserLog().length,
    old = new Set(launcher.windows());
  sh(['example', 'open', 'arduino/motor-current'], 120_000);
  const {page} = await windowAt(launcher, /127\.0\.0\.1:\d+/, {since, title: 'Simplicial', timeout: 90_000, old});
  let port = 0;
  // whatever fails here, the window is closed: left open, its station runs into the journeys after this one
  try {
    // the window starts the package's station and goes to it; until connected it has the wait screen, with no menu
    await page.waitForURL(url => url.searchParams.has('station'), {timeout: 90_000});
    port = Number(new URL(new URL(page.url()).searchParams.get('station')!).port);
    const menubar = page.getByRole('menubar');
    await expect(menubar).toBeVisible({timeout: 90_000});
    await expect(page.getByRole('note', {name: /an example/})).toContainText('read-only');

    const run = async (item: RegExp) => {
      await menubar.getByRole('menuitem', {name: 'Run', exact: true}).click();
      await page.getByRole('menu').getByRole('menuitem', {name: item}).click();
    };
    // the example's flow defaults to this computer, with the station's model in the motor's place
    await run(/^Run settings/);
    const settings = page.getByRole('dialog', {name: /^Run settings/});
    await expect(settings.getByRole('button', {name: 'Runs on'})).toContainText('This computer');
    await page.keyboard.press('Escape');
    await expect(settings).toHaveCount(0);
    await run(/^Run(?! settings| controls)/);
    // the flow has no end of its own: it runs, the station computing its steps, until it is stopped
    const controls = page.getByRole('group', {name: 'Run controls'});
    await expect.poll(async () => Number(/([\d.]+) \/ ∞/.exec(await controls.innerText())?.[1] ?? 0), {timeout: 60_000}).toBeGreaterThan(2);
    await shot(page, info);
    // the Run menu stops a run with Cancel (Stop is the Run controls' button, which the next line waits to be gone)
    await run(/^Cancel/);
    await expect(page.getByRole('button', {name: 'Stop', exact: true})).toHaveCount(0, {timeout: 30_000});
  } finally {
    await page.close().catch(() => {});
  }

  await expect.poll(() => listening(port), {message: `a station still listens on ${port}`, timeout: 40_000}).toBe(false);
});
