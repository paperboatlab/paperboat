import '@paperboatlab/ui/tokens.css';
import '@paperboatlab/ui/ui.css';
import './launcher.css';
import {StrictMode} from 'react';
import {createRoot} from 'react-dom/client';
import {createClient} from '@paperboat/client/browser';
import {App} from './App.tsx';
import {loadSettings} from '@paperboatlab/ui/workspace';
import {bridgeTransport, settingsIO} from './bridge.ts';

document.documentElement.dataset.app = 'paperboat';
const client = createClient(bridgeTransport());
// the settings first (theme, size: the first frame has them), then the Launcher
void loadSettings(settingsIO).then(settings => createRoot(document.getElementById('root')!).render(
  <StrictMode>
    <App client={client} settings={settings} />
  </StrictMode>,
));
