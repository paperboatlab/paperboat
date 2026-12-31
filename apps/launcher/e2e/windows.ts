// What a window a spec has open is held to (paperboat-ui's window types): at a text size of 125 % in a window of 960 by
// 600 its corners are round, its head and keys are in sight, and nothing is cut.

import '../../../scripts/own-folders.mts';
import {expect, type ElectronApplication, type Page} from '@playwright/test';
import {windowFaults} from '@paperboatlab/ui/window-rules';
import type {BrowserWindow, WebContentsView} from 'electron';

/** Checks the window on top of `page`, then gives the app window its size and text size back. `host` is the page of the app
 *  window where `page` is a view that lies over it. */
export async function windowFits(app: ElectronApplication, page: Page, host = page) {
  const win = await app.browserWindow(host);
  const was = await win.evaluate((w: BrowserWindow) => {
    const pages = [w.webContents, ...w.contentView.children.map(v => (v as WebContentsView).webContents)];
    const state = {least: w.getMinimumSize(), size: w.getContentSize(), zoom: pages.map(c => c.getZoomFactor())};
    w.setMinimumSize(1, 1);
    w.setContentSize(960, 600);
    for (const c of pages) c.setZoomFactor(1.25);
    return state;
  });
  // a spec that gave its page a size of its own holds it there: the window's content doesn't reach it
  const view = page.viewportSize();
  try {
    if (view) await page.setViewportSize({width: 960, height: 600});
    await expect.poll(() => page.evaluate(() => innerWidth)).toBe(768);
    await expect.poll(() => page.evaluate(windowFaults)).toEqual([]);
  } finally {
    await win.evaluate((w: BrowserWindow, s) => {
      const pages = [w.webContents, ...w.contentView.children.map(v => (v as WebContentsView).webContents)];
      for (const [i, c] of pages.entries()) c.setZoomFactor(s.zoom[i] ?? 1);
      w.setContentSize(s.size[0], s.size[1]);
      w.setMinimumSize(s.least[0], s.least[1]);
    }, was);
    if (view) await page.setViewportSize(view);
  }
}
