// Pure HubScope helpers (no React/JSX): scope keys, remote host formatting, and HubButton/RecentHubItem mapping.
import {parseRemoteHubUrl, type HubConnectivity, type HubScope, type RecentHubEntry} from '@paperboat/client/browser';
import type {Hub as KitHub, RecentHubItem} from '@paperboatlab/ui/hub';

export function scopeKeyOf(scope: HubScope): string {
  if (scope.kind === 'none') return 'none';
  if (scope.kind === 'local') return `local:${scope.hub.id}:${scope.hub.path}`;
  return `remote:${scope.hub.id}:${scope.hub.url}`;
}

export function remoteHostLabel(url: string): string {
  try {
    return new URL(url).host;
  } catch {
    const parsed = parseRemoteHubUrl(url);
    return parsed ? new URL(parsed.url).host : url;
  }
}

/** The kit's Hub for the scope: a local hub that can't be used is `missing`, and `notHub` when its folder is there with no hub
 *  settings, so the kit's pill says "isn't a hub" there and "can't find the folder" only for a folder that is gone. */
export function toKitHub(scope: HubScope, connectivity: HubConnectivity, localMissing = false, localNotHub = false): KitHub | null {
  if (scope.kind === 'none') return null;
  if (scope.kind === 'local') {
    return {
      id: scope.hub.id,
      name: scope.hub.name,
      place: 'local',
      path: scope.hub.path,
      missing: localMissing || localNotHub,
      ...(localNotHub ? {notHub: true} : {}),
    };
  }
  return {
    id: scope.hub.id,
    name: scope.hub.name,
    place: 'remote',
    path: scope.hub.url,
    address: remoteHostLabel(scope.hub.url),
    remoteStatus: connectivity,
  };
}

export function toRecentHubItems(entries: readonly RecentHubEntry[]): RecentHubItem[] {
  return entries.map(entry =>
    entry.kind === 'local'
      ? {
          id: `local:${entry.id}:${entry.path}`,
          name: entry.name,
          place: 'local',
          path: entry.path,
          connectedAt: entry.lastConnectedAt,
        }
      : {
          id: `remote:${entry.url}`,
          name: entry.name,
          place: 'remote',
          path: entry.url,
          address: remoteHostLabel(entry.url),
          connectedAt: entry.lastConnectedAt,
        },
  );
}
