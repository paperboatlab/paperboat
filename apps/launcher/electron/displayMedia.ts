// Which getDisplayMedia request the Launcher grants (Screenshot and annotate, the kit's): only a page's own
// window, never another window or the screen. Electron captures the whole webContents a granted frame is in, so an
// <iframe> must never be granted (it would capture the page that embeds it): only a main frame whose page is the
// Launcher's own (file:) or an app's local page. No electron import, so the test reads it.

/** The part of Electron's WebFrameMain this needs. */
export type RequestingFrame = {url: string; parent: unknown; isDestroyed?: () => boolean};

/** An app's local page, or the Launcher's own. */
export const onThisComputer = (url: string) => /^http:\/\/(127\.0\.0\.1|localhost):\d+\//.test(url) || url.startsWith('file:');

/** The frame to share (its own window), or null to refuse the request. */
export function displayMediaGrant<F extends RequestingFrame>(frame: F | null | undefined): F | null {
  if (!frame || frame.isDestroyed?.() || frame.parent) return null;
  return onThisComputer(frame.url) ? frame : null;
}
