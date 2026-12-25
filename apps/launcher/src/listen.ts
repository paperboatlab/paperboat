// paperboatd's events as the kit's hooks take them, from the client that follows them (its `watch`).
import type {Client} from '@paperboat/client/browser';

/** `on` with each event that comes from now on, in the shape an app's server sends it to its page; returns the stop. */
export function listen(client: Pick<Client, 'getState' | 'subscribe'>, on: (event: unknown) => void) {
  let last = client.getState().events.at(-1);
  return client.subscribe(() => {
    const {events} = client.getState();
    if (events.at(-1) === last) return;
    const news = events.slice(events.lastIndexOf(last!) + 1); // the last one known may be gone: all of them are new then
    last = events.at(-1);
    for (const event of news) on({type: 'runtime', event});
  });
}
