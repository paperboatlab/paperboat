import '@paperboatlab/ui/tokens.css';
import '@paperboatlab/ui/ui.css';
import './launcher.css';
import {StrictMode} from 'react';
import {createRoot} from 'react-dom/client';
import {emptyHubState, type HubState} from '@paperboat/client/browser';
import {loadSettings} from '@paperboatlab/ui/workspace';
import {App} from './App.tsx';
import {bridge, settingsIO} from './bridge.ts';
import {HubScopeProvider} from './hubScope.tsx';

document.documentElement.dataset.app = 'paperboat';
// Settings and active hub state first so the first frame renders the right theme, scale, and hub pill.
void Promise.all([
  loadSettings(settingsIO),
  bridge()
    .hubStateGet()
    .catch(() => emptyHubState()),
]).then(([settings, hubState]) =>
  createRoot(document.getElementById('root')!).render(
    <StrictMode>
      <HubScopeProvider initialState={hubState as HubState}>
        <App settings={settings} />
      </HubScopeProvider>
    </StrictMode>,
  ),
);
