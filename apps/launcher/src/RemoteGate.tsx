// Remote hub connectivity gate: ensures workspace pages never silently fall back to local machine
// data while a remote hub is connecting, requires sign-in, or is unreachable.

import {Icon, Key, Spinner} from '@paperboatlab/ui';
import {HubGone} from '@paperboatlab/ui/hub';
import {failureSays, remoteHostLabel, remoteTrouble, useHubScope} from './hubScope.tsx';
import {RemoveFromList, useListedHubs} from './serverHubs.tsx';

export function RemoteGate({pageLabel, onOpenHubs}: {pageLabel: string; onOpenHubs?: () => void}) {
  const {scope, connectivity, authRequired, remoteError, checkRemoteHealth, signInRemote, disconnect, forgetRemoteHub, remoteFetchFor} =
    useHubScope();
  // a hub that asks who this is may be one that took them out: a sign-in would not help then
  const asked = useListedHubs(scope.kind === 'remote' && authRequired ? [scope.hub] : [], remoteFetchFor);
  if (scope.kind !== 'remote' || connectivity === 'available') return null;
  const goneBy = authRequired ? asked[scope.hub.url]?.goneBy : undefined;
  if (goneBy)
    return (
      <div className="bay">
        <section className="panel page" aria-label={pageLabel}>
          <div className="remote-gate" role="status">
            <div className="remote-gate-icon">
              <Icon name="hub" />
            </div>
            <b>{scope.hub.name}</b>
            <HubGone by={goneBy} />
            <div className="remote-gate-actions">
              <RemoveFromList primary onRemove={() => void forgetRemoteHub(scope.hub.url)} />
              {onOpenHubs && (
                <Key kind="quiet" onClick={onOpenHubs}>
                  Hubs…
                </Key>
              )}
            </div>
          </div>
        </section>
      </div>
    );
  const host = remoteHostLabel(scope.hub.url);
  const trouble = remoteTrouble({connectivity, authRequired, error: remoteError});
  return (
    <div className="bay">
      <section className="panel page" aria-label={pageLabel}>
        <div className="remote-gate" role="status">
          <div className="remote-gate-icon">
            {trouble ? <Icon name="hub" /> : <Spinner size={24} label={`Connecting to ${scope.hub.name}`} />}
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
              Close hub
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
