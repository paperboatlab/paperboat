// Remote hub connectivity gate: ensures workspace pages never silently fall back to local machine
// data while a remote hub is connecting, requires sign-in, or is unreachable.

import {Icon, Key, Spinner} from '@paperboatlab/ui';
import {failureSays, remoteHostLabel, remoteTrouble, useHubScope} from './hubScope.tsx';

export function RemoteGate({pageLabel, onOpenHubs}: {pageLabel: string; onOpenHubs?: () => void}) {
  const {scope, connectivity, authRequired, remoteError, checkRemoteHealth, signInRemote, disconnect} = useHubScope();
  if (scope.kind !== 'remote' || connectivity === 'available') return null;
  const host = remoteHostLabel(scope.hub.url);
  const trouble = remoteTrouble({connectivity, authRequired, error: remoteError});
  return (
    <div className="bay">
      <section className="panel page" aria-label={pageLabel}>
        <div className="remote-gate" role="status">
          <div className="remote-gate-icon">
            {trouble ? <Icon name="hub" size={24} /> : <Spinner size={24} label={`Connecting to ${scope.hub.name}`} />}
          </div>
          <b>{trouble ? scope.hub.name : `Connecting to ${scope.hub.name}`}</b>
          <p className="muted mono">{host}</p>
          {trouble && <p title={trouble.code}>{trouble.words}</p>}
          <div className="remote-gate-actions">
            {trouble?.signIn && (
              <Key kind="primary" icon="hub" onClick={() => void signInRemote(scope.hub)}>
                Sign in…
              </Key>
            )}
            {trouble && !trouble.signIn && (
              <Key kind="primary" icon="debug-restart" onClick={() => void checkRemoteHealth()}>
                Try again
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

/** A page's failed request, in words, a remote hub's code in the tooltip. */
export function Failure({error}: {error: string}) {
  const {words, code} = failureSays(error, useHubScope().scope.kind === 'remote');
  return (
    <span className="bad" title={code}>
      {words}
    </span>
  );
}
