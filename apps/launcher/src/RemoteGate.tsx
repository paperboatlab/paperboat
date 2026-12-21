// Remote hub connectivity gate: ensures workspace pages never silently fall back to local machine
// data while a remote hub is connecting, requires sign-in, or is unreachable.

import {Icon, Key, Spinner} from '@paperboatlab/ui';
import {remoteHostLabel, useHubScope} from './hubScope.tsx';

export function RemoteGate({pageLabel, onOpenHubs}: {pageLabel: string; onOpenHubs?: () => void}) {
  const {scope, connectivity, authRequired, remoteError, checkRemoteHealth, signInRemote, disconnect} = useHubScope();
  if (scope.kind !== 'remote' || connectivity === 'available') return null;
  const host = remoteHostLabel(scope.hub.url);
  return (
    <div className="bay">
      <section className="panel page" aria-label={pageLabel}>
        <div className="remote-gate" role="status">
          <div className="remote-gate-icon">
            {connectivity === 'connecting' ? (
              <Spinner size={24} label={`Connecting to ${scope.hub.name}`} />
            ) : (
              <Icon name="hub" size={24} />
            )}
          </div>
          {connectivity === 'connecting' ? (
            <>
              <b>Connecting to {scope.hub.name}</b>
              <p className="muted mono">{host}</p>
            </>
          ) : authRequired ? (
            <>
              <b>Sign in required for {scope.hub.name}</b>
              <p className="muted mono">{host}</p>
              <p className="muted">This remote hub needs your developer code before {pageLabel.toLowerCase()} can load.</p>
            </>
          ) : (
            <>
              <b className="bad">{scope.hub.name} is unavailable</b>
              <p className="muted mono">{host}</p>
              {remoteError && <p className="muted">{remoteError}</p>}
            </>
          )}
          <div className="remote-gate-actions">
            {authRequired && (
              <Key kind="primary" icon="hub" onClick={() => void signInRemote(scope.hub)}>
                Sign in…
              </Key>
            )}
            {connectivity === 'unavailable' && (
              <Key kind={authRequired ? undefined : 'primary'} icon="debug-restart" onClick={() => void checkRemoteHealth()}>
                Reconnect
              </Key>
            )}
            {onOpenHubs && (
              <Key kind="quiet" onClick={onOpenHubs}>
                Hubs…
              </Key>
            )}
            <Key kind="quiet" onClick={() => void disconnect()}>
              Disconnect
            </Key>
          </div>
        </div>
      </section>
    </div>
  );
}
