// What a page in the Launcher's windows may ask of the system: the camera, the microphone, the screen, the location,
// notifications, reading the clipboard, another program's link and the rest of Electron's permissions. Electron
// grants whatever no handler refuses, so every session gets one (main.ts). A remote hub's pages (each hub's own
// session) get only what any page may; a local window's (the default session) get what they ask when their address is
// this computer's. No electron import, so the test reads it.

import {onThisComputer} from './displayMedia.ts';

/** Any page's: plain text or a picture onto the clipboard, and full screen (the kit's media player and figures). */
const ANY_PAGE: ReadonlySet<string> = new Set(['clipboard-sanitized-write', 'fullscreen']);

/** Whether the page at `url` may have `permission`; `remote`: its session is a remote hub's. */
export const mayAsk = (permission: string, url: string | undefined, remote: boolean) =>
  ANY_PAGE.has(permission) || (!remote && !!url && onThisComputer(url));
