// The streams the Launcher's pages follow, by page (its webContents) and the stream's id there: a reload starts the
// page's ids again at 1, so what the page it replaced followed stops then, never to feed the new page twice (QA of
// 0.6.0, N9: three toasts a change). One that ends by itself (paperboatd restarted) is let go too (#207), and the page
// told, so that it follows again. No Electron here: test/pageStreams.test.ts.
import type {Transport} from '@paperboat/client';

export function pageStreams() {
  const streams = new Map<string, () => void>();
  const stop = (key: string) => {
    streams.get(key)?.();
    streams.delete(key);
  };
  return {
    follow(page: number, id: number, s: ReturnType<Transport['stream']>, ended?: () => void) {
      const key = `${page}:${id}`;
      stop(key); // the page before a reload's, under the same id
      streams.set(key, s.stop);
      // (another may have its place by the time this one is over)
      void s.done.then(() => streams.get(key) === s.stop && (streams.delete(key), ended?.()));
    },
    stop: (page: number, id: number) => stop(`${page}:${id}`),
    stopPage(page: number) {
      for (const key of streams.keys()) if (key.startsWith(`${page}:`)) stop(key);
    },
    /** How many are held. */
    get size() {
      return streams.size;
    },
  };
}
