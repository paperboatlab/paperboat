// A shared hub's page in a browser: the Launcher's page with this hub and no other, served by the gateway at the hub's
// address (apps/share). It asks the gateway as a Launcher does (@paperboat/client), with this browser's sign-in.
import '@paperboatlab/ui/tokens.css';
import '@paperboatlab/ui/ui.css';
import './launcher.css';
import {StrictMode} from 'react';
import {createRoot} from 'react-dom/client';
import {setMarkBase} from '@paperboatlab/ui';
import {loadSettings} from '@paperboatlab/ui/workspace';
import {App} from './App.tsx';
import {settingsIO} from './bridge.ts';
import {HubScopeProvider} from './hubScope.tsx';
import {hubFetch, webBridge} from './webBridge.ts';

// scripts/page.ts: the folder the app marks were built into, named by what they hold
declare const __MARKS__: string;

document.documentElement.dataset.app = 'paperboat';
window.paperboat = webBridge();
// the hub's address, "/h/<id>": the page's own
const url = location.origin + (/^\/h\/[a-zA-Z0-9_-]+/.exec(location.pathname)?.[0] ?? '');
setMarkBase(`${url}/${__MARKS__}`);

void Promise.all([
  loadSettings(settingsIO),
  hubFetch(`${url}/api/launcher/health`).then(r => r.json() as Promise<{hub: {id: string; name: string; server?: boolean}}>),
]).then(([settings, {hub}]) => {
  document.title = `${hub.name} · Paperboat`;
  const here = {id: hub.id, hubId: hub.id, name: hub.name, url, lastConnectedAt: new Date().toISOString()};
  createRoot(document.getElementById('root')!).render(
    <StrictMode>
      <HubScopeProvider
        initialState={{active: {kind: 'remote', hub: here}, remoteHubs: [here], recent: []}}
        remoteFetchFactory={() => hubFetch}
      >
        <App settings={settings} hubWhere={hub.server ? 'on a server' : 'shared hub'} />
      </HubScopeProvider>
    </StrictMode>,
  );
});
