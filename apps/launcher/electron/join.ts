// Following a link of an invitation to a hub on a server (joinLink.ts). The code stays here, in the main process: the
// window is told what the server says about it, which it shows as text, and only its Join joins. Each invitation has a
// session of its own, in memory, until somebody has joined: then its cookies move into the hub's own store. No
// Electron here, so the test can read it: main.ts hands in the sessions.
import {parseRemoteHubUrl, type RemoteHubConnection} from '@paperboat/client';
import type {InvitationLink} from './joinLink.ts';

/** What a server answered; `status` 0: it was not reached. */
export type Answer = {status: number; data: unknown};

/** What the window shows. Nothing in it is the code, the ticket or a session. */
export type Invitation = {
  id: number;
  /** The server's address, as the link has it. */
  host: string;
  /** Asking the server. */
  busy: boolean;
  /** What the server says, once it did. */
  hub?: string;
  by?: string;
  forHost?: boolean;
  /** The name typed on the invitation's page, for the field "Your name"; '' when none came. */
  name: string;
  /** The link lets nobody in: it was used, is off, or the hub is full; `old`: the app's ticket is over. */
  over?: 'used' | 'off' | 'full' | 'old';
  /** What went wrong just now; Join, or Try again, may work. */
  error?: 'name' | 'wait' | 'away' | 'unreached' | 'unwritten' | 'failed';
};

export type Deps = {
  /** POSTs JSON to `url` from the session named `partition`, saying that it comes from the server's own page. */
  post: (partition: string, url: string, body: object) => Promise<Answer>;
  saved: () => readonly RemoteHubConnection[];
  partitionOf: (hub: RemoteHubConnection) => string;
  /** Keeps a hub that was joined: its address, and the session made in `partition`. */
  keep: (hub: {url: string; name: string}, partition: string) => Promise<RemoteHubConnection>;
  /** The hub is chosen, under Server. */
  open: (hub: RemoteHubConnection) => void;
  /** A session of an invitation that is over. */
  forget: (partition: string) => void;
  /** The window's invitation, or none. */
  show: (invitation: Invitation | null) => void;
};

const text = (v: unknown) => (typeof v === 'string' ? v.slice(0, 100) : '');
const record = (v: unknown): Record<string, unknown> => (v && typeof v === 'object' ? (v as Record<string, unknown>) : {});
/** A hub's page as the server names it: a path on its own origin and nothing else. */
const HUB_PATH = /^\/h\/[A-Za-z0-9_-]{1,64}\/$/;

const trouble = (status: number): NonNullable<Invitation['error']> =>
  status === 429 ? 'wait' : status === 503 ? 'away' : status === 0 ? 'unreached' : 'failed';

export function createInvitations(deps: Deps) {
  let count = 0;
  let now: {view: Invitation; link: InvitationLink; code?: string} | null = null;
  // a Join that is on its way is waited for: whoever it lets in keeps the hub
  let joining: Promise<void> | null = null;

  const partition = (id: number) => `invitation-${id}`;
  const current = (id: number) => (now?.view.id === id ? now : null);

  function put(id: number, change: Partial<Invitation>) {
    const it = current(id);
    if (!it) return;
    it.view = {...it.view, ...change};
    deps.show(it.view);
  }

  function drop() {
    if (!now) return;
    deps.forget(partition(now.view.id));
    now = null;
  }

  function close() {
    drop();
    deps.show(null);
  }

  /** A saved hub of the same server in which this computer is already in by this link, else null. */
  async function mine(origin: string, code: string) {
    for (const hub of deps.saved()) {
      const at = parseRemoteHubUrl(hub.url);
      if (at?.origin !== origin) continue;
      const answer = record((await deps.post(deps.partitionOf(hub), `${origin}/join/look`, {code})).data);
      if (answer.here === true && answer.url === `${at.basePath}/`) return hub;
    }
    return null;
  }

  /** Reads what the link is worth, from its beginning or from where it failed. */
  async function read(id: number) {
    const it = current(id);
    if (!it) return;
    put(id, {busy: true, error: undefined});
    const {origin} = it.link;
    if (!it.code) {
      if ('code' in it.link) it.code = it.link.code;
      else {
        const {status, data} = await deps.post(partition(id), `${origin}/join/code`, {ticket: it.link.ticket});
        if (!current(id)) return;
        const given = record(data);
        if (status === 410) return put(id, {busy: false, over: 'old'});
        if (status !== 200 || typeof given.code !== 'string') return put(id, {busy: false, error: trouble(status)});
        it.code = given.code;
        if (typeof given.name === 'string' && given.name) put(id, {name: text(given.name)});
      }
    }
    const {status, data} = await deps.post(partition(id), `${origin}/join/look`, {code: it.code});
    if (!current(id)) return;
    const answer = record(data);
    if (status !== 200) return put(id, {busy: false, error: trouble(status)});
    if (answer.state !== 'open' && answer.state !== 'used') return put(id, {busy: false, over: 'off'});
    // in already: the hub opens, and the link stays as it is
    const hub = await mine(origin, it.code);
    if (!current(id)) return;
    if (hub) {
      close();
      return deps.open(hub);
    }
    put(id, {
      busy: false,
      hub: text(record(answer.hub).name),
      by: text(answer.by),
      forHost: answer.for === 'host',
      ...(answer.state === 'used' ? {over: 'used' as const} : {}),
    });
  }

  async function send(name: string, origin: string, code: string, id: number, typed: string) {
    put(id, {busy: true, error: undefined, name: typed});
    const {status, data} = await deps.post(partition(id), `${origin}/join`, {code, name: typed});
    const answer = record(data);
    if (status === 200 && typeof answer.url === 'string' && HUB_PATH.test(answer.url)) {
      try {
        const hub = await deps.keep({url: origin + answer.url.slice(0, -1), name}, partition(id));
        close();
        return deps.open(hub);
      } catch {
        return put(id, {busy: false, error: 'failed'});
      }
    }
    if (status === 400 && answer.error === 'name') return put(id, {busy: false, error: 'name'});
    if (status === 409 && (answer.state === 'used' || answer.state === 'full' || answer.state === 'off'))
      return put(id, {busy: false, over: answer.state});
    put(id, {busy: false, error: status === 500 && answer.error === 'unwritten' ? 'unwritten' : trouble(status)});
  }

  return {
    current: () => now?.view ?? null,

    /** A link that came in. It replaces the one that was asked about. */
    async follow(link: InvitationLink) {
      while (joining) await joining;
      drop();
      const id = ++count;
      now = {link, view: {id, host: new URL(link.origin).host, busy: true, name: ''}};
      deps.show(now.view);
      await read(id);
    },

    retry: (id: number) => read(id),

    /** The press on Join. */
    async join(id: number, typed: string) {
      const it = current(id);
      // only a form that asks: one the server has described, with nothing under way
      if (!it?.code || it.view.busy || it.view.over || it.view.hub === undefined) return;
      joining = send(it.view.hub, it.link.origin, it.code, id, typed).finally(() => (joining = null));
      return joining;
    },

    /** Cancel, or the window went. Not while a Join is on its way. */
    cancel(id: number) {
      if (current(id) && !joining) close();
    },
  };
}
