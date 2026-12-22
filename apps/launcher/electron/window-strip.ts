// The Launcher's window keys for a remote hub's page that draws none (its sign-in page, an app older than this, a
// page that failed to load): a strip at the top of the window, the page moved down by it. The preload draws it in the
// page's own document: it can do nothing the page can't already do through window.paperboatWindow, so a page that
// hides or presses it loses only its own window's keys. No window.paperboatShell, nothing of this computer.
import {webFrame} from 'electron';
import type {WindowControls} from './bridge.ts';

const HEIGHT = 40;
const WAIT = 2000; // a page's own bar may still be on its way

// the kit's chrome-minimize, chrome-maximize, chrome-restore and chrome-close
const ICONS = {
  minimize: 'M14 8v1H3V8h11z',
  maximize: 'M3 3v10h10V3H3zm9 9H4V4h8v8z',
  restore: 'M3 5v9h9V5H3zm8 8H4V6h7v7zM5 5h1V4h7v7h-1v1h2V3H5v2z',
  close: 'M7.116 8l-4.558 4.558.884.884L8 8.884l4.558 4.558.884-.884L8.884 8l4.558-4.558-.884-.884L8 7.116 3.442 2.558l-.884.884L7.116 8z',
};

// inserted as the person's own style, so no rule of the page's wins over it; the page's height is what the strip leaves
const rules = (ground: string, line: string, muted: string, text: string, hover: string) => `
paperboat-strip { background: ${ground} !important; border-bottom: 1px solid ${line} !important; color: ${muted} !important; }
paperboat-strip button { color: ${muted} !important; }
paperboat-strip button:hover { background: ${hover} !important; color: ${text} !important; }
paperboat-strip button:focus-visible { outline: 2px solid ${text} !important; }`;
const CSS = `
html { box-sizing: border-box !important; height: 100% !important; padding-top: ${HEIGHT}px !important; }
/* a page that fills the window by vh (the sign-in page) fills what is left of it */
body { box-sizing: border-box !important; min-height: calc(100vh - ${HEIGHT}px) !important; }
paperboat-strip { all: initial !important; position: fixed !important; top: 0 !important; left: 0 !important; right: 0 !important;
  height: ${HEIGHT}px !important; box-sizing: border-box !important; z-index: 2147483647 !important; display: flex !important;
  justify-content: flex-end !important; align-items: center !important; gap: 2px !important; padding: 0 6px !important;
  font: 13px system-ui, sans-serif !important; -webkit-app-region: drag !important; user-select: none !important; }
paperboat-strip button { all: unset !important; box-sizing: border-box !important; height: 30px !important;
  min-width: 34px !important; display: grid !important; place-items: center !important; border-radius: 6px !important;
  -webkit-app-region: no-drag !important; }
paperboat-strip button.text { padding: 0 12px !important; margin-right: 8px !important; }
paperboat-strip svg { width: 16px !important; height: 16px !important; fill: currentColor !important; }
${rules('#eaeae6', '#cfcfca', '#55554f', '#161616', '#e1e1dd')}
@media (prefers-color-scheme: dark) { ${rules('#1a1a1a', '#2e2e2e', '#a3a39e', '#e9e9e4', '#151515')} }`;

const icon = (path: string) => {
  const ns = 'http://www.w3.org/2000/svg';
  const svg = document.createElementNS(ns, 'svg'),
    p = document.createElementNS(ns, 'path');
  svg.setAttribute('viewBox', '0 0 16 16');
  p.setAttribute('d', path);
  p.setAttribute('fill-rule', 'evenodd');
  svg.append(p);
  return svg;
};

const key = (name: string, run: () => void, path?: string) => {
  const b = document.createElement('button');
  b.type = 'button';
  b.title = name;
  b.setAttribute('aria-label', name);
  if (path) b.append(icon(path));
  else (b.className = 'text'), (b.textContent = name);
  b.addEventListener('click', run);
  return b;
};

/** The strip, over `w`; `cancel`: the page is one to back out of (a sign-in), shown at once with a Cancel key. */
export function windowStrip(w: WindowControls, cancel: boolean) {
  let claims = 0,
    timer: ReturnType<typeof setTimeout> | undefined,
    shown: {el: HTMLElement; css: string; stop: () => void} | null = null;

  const hide = () => {
    clearTimeout(timer);
    if (!shown) return;
    shown.stop();
    shown.el.remove();
    webFrame.removeInsertedCSS(shown.css);
    shown = null;
  };
  const show = () => {
    if (shown || claims) return;
    const el = document.createElement('paperboat-strip');
    el.setAttribute('role', 'group');
    el.setAttribute('aria-label', 'Window');
    if (cancel) el.append(key('Cancel', () => w.close()));
    let stop = () => {};
    // macOS keeps its own lights at the strip's left
    if (w.platform !== 'darwin') {
      const max = key('Maximize', () => w.toggleMaximize(), ICONS.maximize);
      el.append(
        key('Minimize', () => w.minimize(), ICONS.minimize),
        max,
        key('Close', () => w.close(), ICONS.close),
      );
      stop = w.onMaximized(on => {
        const name = on ? 'Restore' : 'Maximize';
        max.title = name;
        max.setAttribute('aria-label', name);
        max.replaceChildren(icon(on ? ICONS.restore : ICONS.maximize));
      });
    }
    const css = webFrame.insertCSS(CSS, {cssOrigin: 'user'});
    document.documentElement.append(el);
    shown = {el, css, stop};
  };
  const later = (ms: number) => {
    clearTimeout(timer);
    timer = setTimeout(show, ms);
  };
  addEventListener('DOMContentLoaded', () => later(cancel ? 0 : WAIT));

  /** The page draws window keys of its own (the kit's WindowKeys, on mount): the strip goes until it gives them up. */
  return function claim() {
    claims++;
    hide();
    let held = true;
    return () => {
      if (!held) return;
      held = false;
      if (--claims === 0) later(WAIT);
    };
  };
}
