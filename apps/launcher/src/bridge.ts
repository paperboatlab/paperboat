// The page's transport: the main process runs the CLI (electron/main.ts) through window.paperboat.
import {CliError, type RemoteFetchFn, type Transport} from '@paperboat/client/browser';
import type {Bridge} from '../electron/bridge.ts';
import type {SettingsIO} from '@paperboatlab/ui/workspace';

declare global {
  interface Window {
    paperboat: Bridge;
  }
}

export const bridge = () => window.paperboat;
/** A shared hub's page in a browser (src/webBridge.ts), not the Launcher's own window. */
export const isBrowser = () => window.paperboat.browser === true;

/** Remote fetch routed through the saved hub's isolated Electron session partition. */
export function partitionRemoteFetch(hubId: string, b: Bridge = window.paperboat): RemoteFetchFn {
  return async (url, init) => {
    const headers: Record<string, string> = {};
    if (init?.headers) {
      for (const [k, v] of new Headers(init.headers).entries()) headers[k] = v;
    }
    const res = await b.hubRemoteFetch(hubId, url, {
      method: init?.method,
      headers,
      body: typeof init?.body === 'string' ? init.body : undefined,
    });
    if (res.status === 0) throw new TypeError(res.error ?? 'network error');
    // a Response can have no body with these, not even an empty one
    const body = [204, 205, 304].includes(res.status) ? null : res.body;
    return new Response(body, {status: res.status, headers: {'content-type': 'application/json'}});
  };
}

/** settings.json through the CLI (`paperboat settings`, `settings set`: its lock), live as main pushes it. */
export const settingsIO: SettingsIO = {
  get: () => window.paperboat.settingsGet(),
  put: patch => window.paperboat.settingsSet(patch),
  watch: on => window.paperboat.onSettings(on),
  // the page going: main runs the CLI (it outlives the page), nothing waited for
  flush: patch => window.paperboat.settingsFlush(patch),
};

export function bridgeTransport(b: Bridge = window.paperboat): Transport {
  return {
    async call(argv, onLine, json = true, _signal, run) {
      const r = await b.call(argv, json, l => onLine?.(l), run);
      if (!r.ok) throw new CliError(r.error ?? 'failed', r.code ?? 1, r.extra ?? {});
      return r.value;
    },
    stream(argv, onItem) {
      let end = () => {};
      const done = new Promise<void>(r => (end = r));
      return {stop: b.stream(argv, onItem, () => end()), done};
    },
  };
}
