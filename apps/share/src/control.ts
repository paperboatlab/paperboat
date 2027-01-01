// The command's socket: share.sock in Paperboat's runtime folder, which only this user can reach, so nothing on it asks
// who is there. `paperboat share` asks the running service there (src/cli/share.cpp):
//
//   GET /                    {version: 1, paperboat, service: systemd | terminal,
//                             hubs: [{id, name, folder, open, address, running, here?, error?}]}
//                             `here`: how many others are in the hub now, left out where nobody is
//   POST /address            {open, name}: one step further towards the address of hubs open to `open`, the node named
//                             after the hub `name`; asked again until it is there. {state: starting}, {state: signin |
//                             approve | allow, url} (a page for the person to open) or {state: ready, address, account}.
//                             409 with the reason where there can be none
//   POST /hubs               {folder, open, path?}: shares it, answered once it is served: {id, name, address}. `path`:
//                             the caller's PATH, for the apps the service starts from then on
//   POST /hubs/<id>/host-link  a link that makes its opener the host, once: {link, until, people}. 409 until it is served
//   DELETE /hubs[/<id>]      stops sharing one hub, or every hub: 204
import {chmodSync, lstatSync, mkdirSync, rmSync} from 'node:fs';
import http, {type IncomingMessage, type ServerResponse} from 'node:http';
import net from 'node:net';
import {join} from 'node:path';
import {opens, type Open} from './shared.ts';

export type Control = {
  status(): unknown;
  address(open: Open, name: string): Promise<unknown>;
  share(folder: string, open: Open, path?: string): Promise<unknown>;
  /** Undefined: no such hub. */
  hostLink(id: string): unknown;
  /** Undefined: no such hub. Else what is done once the answer is out. */
  stop(id?: string): Promise<(() => void) | undefined>;
};

// a PATH can be long
const limit = 64 * 1024;

async function body(req: IncomingMessage) {
  if (req.headers['content-type'] !== 'application/json') return undefined;
  let text = '';
  for await (const part of req) {
    text += part;
    if (text.length > limit) return undefined;
  }
  try {
    const read = JSON.parse(text) as unknown;
    return read && typeof read === 'object' && !Array.isArray(read) ? (read as Record<string, unknown>) : undefined;
  } catch {
    return undefined;
  }
}

function send(res: ServerResponse, status: number, payload?: unknown, then?: () => void) {
  res.writeHead(status, payload === undefined ? {} : {'content-type': 'application/json'});
  res.end(payload === undefined ? undefined : JSON.stringify(payload), then);
}

async function answer(control: Control, req: IncomingMessage, res: ServerResponse) {
  if (req.method === 'GET' && req.url === '/') return send(res, 200, control.status());
  if (req.method === 'POST' && req.url === '/address') {
    const {open, name, ...more} = (await body(req)) ?? {};
    if (!opens.includes(open as Open) || typeof name !== 'string' || !name || Object.keys(more).length)
      return send(res, 400, {error: 'Expected who may reach the hub, and its name.'});
    return send(res, 200, await control.address(open as Open, name));
  }
  if (req.method === 'POST' && req.url === '/hubs') {
    const asked = await body(req);
    const {folder, open, path, ...more} = asked ?? {};
    if (
      !asked ||
      typeof folder !== 'string' ||
      !folder ||
      !opens.includes(open as Open) ||
      (path !== undefined && (typeof path !== 'string' || !path || path.includes('\0'))) ||
      Object.keys(more).length
    )
      return send(res, 400, {error: 'Expected a hub folder and who may reach it.'});
    return send(res, 200, await control.share(folder, open as Open, path as string | undefined));
  }
  const link = /^\/hubs\/([A-Za-z0-9_-]{1,64})\/host-link$/.exec(req.url ?? '');
  if (req.method === 'POST' && link) {
    const made = control.hostLink(link[1]);
    return made ? send(res, 200, made) : send(res, 404, {error: 'That hub is not shared.'});
  }
  const stop = /^\/hubs(?:\/([A-Za-z0-9_-]{1,64}))?$/.exec(req.url ?? '');
  if (req.method === 'DELETE' && stop) {
    const then = await control.stop(stop[1]);
    return then ? send(res, 204, undefined, then) : send(res, 404, {error: 'That hub is not shared.'});
  }
  send(res, 404, {error: 'No such request.'});
}

const answers = (file: string) =>
  new Promise<boolean>(resolve => {
    const socket = net.connect(file);
    socket.once('connect', () => {
      socket.destroy();
      resolve(true);
    });
    socket.once('error', () => resolve(false));
  });

/** Takes the command's socket in the runtime folder `runtime`: of two services, one gets it. */
export async function listenControl(runtime: string, control: Control) {
  mkdirSync(runtime, {recursive: true, mode: 0o700});
  const folder = lstatSync(runtime);
  if (!folder.isDirectory() || folder.uid !== process.geteuid?.()) throw Error(runtime + ' is not a folder of this user’s.');
  chmodSync(runtime, 0o700);
  const file = join(runtime, 'share.sock');
  const server = http.createServer((req, res) => {
    answer(control, req, res).catch((error: Error) => {
      if (!res.headersSent) send(res, 409, {error: error.message});
      else res.destroy();
    });
  });
  const listen = () =>
    new Promise<void>((resolve, reject) => {
      server.once('error', reject).listen(file, () => {
        server.off('error', reject);
        resolve();
      });
    });
  try {
    await listen();
  } catch (error) {
    if ((error as NodeJS.ErrnoException).code !== 'EADDRINUSE') throw error;
    if (await answers(file)) throw Error('Paperboat’s share service runs already.');
    rmSync(file, {force: true}); // a service that was killed left it
    await listen();
  }
  chmodSync(file, 0o600);
  return {
    close() {
      server.close();
      rmSync(file, {force: true});
    },
  };
}
