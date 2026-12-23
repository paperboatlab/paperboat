import '@paperboatlab/ui/tokens.css';
import '@paperboatlab/ui/ui.css';
import './launcher.css';
import {StrictMode} from 'react';
import {createRoot} from 'react-dom/client';
import {emptyHubState, type HubState} from '@paperboat/client/browser';
import {loadSettings} from '@paperboatlab/ui/workspace';
import {App} from './App.tsx';
import {bridge, settingsIO} from './bridge.ts';
import {HubsOver, overState} from './HubsOver.tsx';
import {HubScopeProvider} from './hubScope.tsx';

document.documentElement.dataset.app = 'paperboat';
// `?over=`: not the Launcher's window but the Hubs window over an app's (electron/hubs-over.ts)
const query = new URLSearchParams(location.search);

// Settings and active hub state first so the first frame renders the right theme, scale, and hub pill.
void Promise.all([
  loadSettings(settingsIO),
  bridge()
    .hubStateGet()
    .catch(() => emptyHubState()),
])
  .then(([settings, hubState]) => {
    const state = hubState as HubState;
    createRoot(document.getElementById('root')!).render(
      <StrictMode>
        {query.has('over') ? (
          <HubsOver
            settings={settings}
            state={overState(query, state)}
            app={query.get('app') ?? ''}
            path={query.get('path') ?? ''}
            keys={query.get('keys')}
          />
        ) : (
          <HubScopeProvider initialState={state}>
            <App settings={settings} />
          </HubScopeProvider>
        )}
      </StrictMode>,
    );
  })
  .catch(e => {
    if (!query.has('over')) throw e;
    bridge().closeView(); // a page that can't draw leaves no view behind
  });
