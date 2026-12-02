// The page's transport: the main process runs the CLI (electron/main.ts) through window.paperboat.
import {CliError, type Transport} from '@paperboat/client/browser';
import type {Bridge} from '../electron/bridge.ts';
import type {SettingsIO} from '@paperboatlab/ui/workspace';

declare global {
  interface Window {
    paperboat: Bridge;
  }
}

export const bridge = () => window.paperboat;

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
    async call(argv, onLine, json = true) {
      const r = await b.call(argv, json, l => onLine?.(l));
      if (!r.ok) throw new CliError(r.error ?? 'failed', r.code ?? 1, r.extra ?? {});
      return r.value;
    },
    stream(argv, onItem) {
      return {stop: b.stream(argv, onItem), done: new Promise(() => {})};
    },
  };
}
