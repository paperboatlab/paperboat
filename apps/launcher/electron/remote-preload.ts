// A remote hub's page in a Paperboat window: its only door, window.paperboatWindow, the window's own keys, the
// question for the Hubs window, what the Launcher asks about unsaved work, and its own page as a PDF. The page comes from another computer: no
// window.paperboatShell, no CLI, nothing of this one.
import {ipcRenderer} from 'electron';
import {exposeWindow, keysAt, leaveQuestion, pagePdf, unsavedWork, windowControls} from './window-preload.ts';
import {windowStrip} from './window-strip.ts';

const controls = windowControls();
const claim = windowStrip(controls, location.pathname.endsWith('/auth/sign-in'));
exposeWindow({
  ...controls,
  ...leaveQuestion(),
  ...unsavedWork(),
  ...pagePdf(),
  showHubs: () => ipcRenderer.send('win:hubs', undefined, keysAt()),
  // the kit's WindowKeys asks this as it mounts: the page has keys of its own, so the strip goes
  onMaximized(fn) {
    const release = claim(),
      stop = controls.onMaximized(fn);
    return () => (stop(), release());
  },
});
