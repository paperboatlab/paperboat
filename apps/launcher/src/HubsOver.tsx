// The Hubs window over an app's window (electron/hubs-over.ts), drawn by the Launcher's page in a view of its own: the
// hub of the window under it is active and chosen. The Launcher's own chosen hub is never written from here.
import {Dialog, HelpScope, Toasts, WindowKeys, useTheme, useToasts} from '@paperboatlab/ui';
import {useSettings, type LoadedSettings} from '@paperboatlab/ui/workspace';
import type {HubState} from '@paperboat/client/browser';
import {useEffect, useMemo} from 'react';
import {bridge, settingsIO} from './bridge.ts';
import {HELP} from './docs.ts';
import {Hubs, HUBS_FOCUS} from './Hubs.tsx';
import {HubScopeProvider, type HubScopeBridge} from './hubScope.tsx';

/** The scope of the page over a window, as far as it is known at once: the window's saved remote hub. A folder of this
 *  computer is marked when `hub list` answers (Hubs), so nothing waits for it to draw. */
export function overState(query: URLSearchParams, saved: HubState): HubState {
  const hub = query.get('over') === 'remote' ? saved.remoteHubs.find(h => h.url === query.get('url')) : undefined;
  return {...saved, active: hub ? {kind: 'remote', hub} : {kind: 'none'}};
}

// the scope lives in this page only: what would set the Launcher's chosen hub sets this one's
function windowBridge(initial: HubState): HubScopeBridge {
  const b = bridge();
  return {
    hubStateGet: async () => initial,
    hubStateSetActive: async scope => ({...((await b.hubStateGet()) as HubState), active: scope}),
    hubRemoteSave: input => b.hubRemoteSave(input),
    hubRemoteMake: (through, name) => b.hubRemoteMake(through, name),
    hubRemoteRemove: async idOrUrl => ({...((await b.hubRemoteRemove(idOrUrl)) as HubState), active: initial.active}),
    hubRemoteFetch: (...args) => b.hubRemoteFetch(...args),
    hubRemoteSignIn: (url, title) => b.hubRemoteSignIn(url, title),
    hubStationsList: path => b.hubStationsList(path),
  };
}

/** A press on the window's keys is not one beside the dialog: closed on it, the view would be gone before the key's click. */
function useKeysKeep() {
  useEffect(() => {
    const keep = (e: Event) => {
      if (e.target instanceof Element && e.target.closest('.window-keys')) e.stopPropagation();
    };
    window.addEventListener('pointerdown', keep, true); // before the kit's outside press, on the document
    return () => window.removeEventListener('pointerdown', keep, true);
  }, []);
}

export function HubsOver({
  settings: loaded,
  state,
  app,
  path,
  keys,
}: {
  settings: LoadedSettings;
  state: HubState;
  app: string;
  path: string;
  keys: string | null;
}) {
  const [shared] = useSettings(settingsIO, loaded);
  useTheme(shared.theme);
  useKeysKeep();
  // (after the theme's effect: the view is put over the window as this is sent)
  useEffect(() => bridge().viewDrawn(), []);
  const hubBridge = useMemo(() => windowBridge(state), [state]); // one, or each toast would make the hub's client again
  const {toasts, show, dismiss} = useToasts();
  const close = () => bridge().closeView();
  return (
    <HubScopeProvider initialState={state} hubBridge={hubBridge}>
      <HelpScope id={HELP.hubs}>
        <Dialog help={HELP.hubs} title="Hubs" type="finder" className="hubs-dialog frame" focus={HUBS_FOCUS} onClose={close}>
          <Hubs show={show} over={{app, path}} />
        </Dialog>
      </HelpScope>
      {/* the keys of the window under this view, which the view covers */}
      <span className="over-keys" style={keys === null ? undefined : {right: Number(keys)}}>
        <WindowKeys />
      </span>
      <Toasts toasts={toasts} onDismiss={dismiss} />
    </HubScopeProvider>
  );
}
