// A link of an invitation to a hub on a server, as the Launcher takes it: `paperboat://join/<host>[:port]#<ticket>` from
// the system (the button on the invitation's page), or the invitation's own `https://<host>[:port]/join#<code>` put into
// the field of Connect…. A hub shared on the computer's own network alone is had over plain http. Pure; join.ts does the
// rest, and only the window's Join joins.
import {isLocalNetworkHost, isLoopbackHost} from '@paperboat/client/browser';

/** Where to ask, and what with. `origin` is https, or http for an address of the computer's own network. */
export type InvitationLink = {origin: string; ticket: string} | {origin: string; code: string};

// a host name or an address in brackets, with nothing that a URL would read another way
const APP_LINK = /^paperboat:\/\/join\/([a-z0-9.-]+|\[[0-9a-f:.]+\])(:[0-9]{1,5})?#([A-Za-z0-9_-]{16,64})$/i;
const CODE = /^(?:[A-Za-z0-9]{4}-?){2}[A-Za-z0-9]{4}$/;

/** The server's origin for `host`, when the URL reads it as written: no second spelling of another address. The app's
 *  link says no scheme: another computer of the network is asked over plain http, as such a hub is served. */
function originOf(host: string, port = ''): string | null {
  const scheme = isLocalNetworkHost(host) && !isLoopbackHost(host) ? 'http' : 'https';
  try {
    const url = new URL(`${scheme}://${host}${port}`);
    return url.hostname === host.toLowerCase() ? url.origin : null;
  } catch {
    return null;
  }
}

/** The link the system hands over, or null for any other argument. */
export function appLink(arg: string): InvitationLink | null {
  const [, host, port, ticket] = APP_LINK.exec(arg) ?? [];
  const origin = host ? originOf(host, port) : null;
  return origin ? {origin, ticket} : null;
}

/** An argument that is, or means to be, a link of the app's: it goes to no other reader of arguments, and is not passed on. */
export const isAppLink = (arg: string) => /^paperboat:/i.test(arg);

/** The arguments to start again with: a link was asked about once, and is not handed to the next start. */
export const withoutLinks = (argv: readonly string[]) => argv.filter(a => !isAppLink(a));

/** The address of an invitation as somebody pasted it, or null. */
export function pageLink(text: string): InvitationLink | null {
  let url: URL;
  try {
    url = new URL(text.trim());
  } catch {
    return null;
  }
  const code = url.hash.slice(1);
  const taken = url.protocol === 'https:' || (url.protocol === 'http:' && isLocalNetworkHost(url.hostname));
  if (!taken || url.username || url.password || url.search || url.pathname !== '/join' || !CODE.test(code)) return null;
  return {origin: url.origin, code};
}
