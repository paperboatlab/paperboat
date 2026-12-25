// The page a link opens, and what somebody who was taken out reads. Plain pages with the requests of a finished one: the
// kit's page of a link takes this one's place. The code comes after the `#`, which no server sees; the page takes it out
// of the address bar at once and keeps it in the tab's own history entry, where a reload finds it. What a hub or a person
// is called is only ever put in as text.
import {createHash} from 'node:crypto';
import type {ServerResponse} from 'node:http';

const STYLE = `
:root{color-scheme:light dark}
body{font:15px/1.5 system-ui,sans-serif;margin:0;min-height:100vh;display:grid;place-content:center;text-align:center}
main{display:grid;gap:8px;width:min(320px,90vw)}
form{display:grid;gap:8px}
input,button{font:inherit;padding:8px}
[hidden]{display:none}`;

const SCRIPT = `
const code = location.hash.slice(1) || history.state?.code || '';
history.replaceState({code}, '', '/join');
addEventListener('hashchange', () => location.reload());
const el = id => document.getElementById(id);
const form = el('form'), again = el('again'), more = el('more');
const say = (title, line, next) => {
  el('title').textContent = title;
  el('line').textContent = line;
  more.textContent = next || '';
};
const ask = async (path, body) => {
  const reply = await fetch(path, {method: 'POST', headers: {'content-type': 'application/json'}, body: JSON.stringify(body)});
  return {status: reply.status, said: await reply.json().catch(() => ({}))};
};
const show = said => {
  form.hidden = said.state !== 'open';
  const hub = said.hub ? said.hub.name : 'Paperboat';
  if (said.state === 'open') {
    say(hub, said.for === 'host' ? 'You become the host of this hub.' : said.by + ' invites you');
    el('name').focus();
  } else if (said.state === 'used') {
    const next = said.for === 'host' ? 'For a new one, run paperboat share on the server.' : 'Ask ' + said.by + ' for a new one.';
    say(hub, 'This link has been used. It worked once.', next);
  } else if (said.state === 'full') more.textContent = 'This hub is full.';
  else say('Paperboat', 'This link no longer works.', 'Ask for a new one.');
};
const failed = (status, said) => {
  more.textContent =
    status === 429 ? 'Too many tries. Wait a moment, then try again.'
    : status === 503 ? "This hub isn't reachable right now. Try again in a moment."
    : said.error === 'unwritten' ? "This hub can't keep your sign-in right now. Tell the person who shares it."
    : 'That did not work. Try again.';
};
async function look() {
  again.hidden = true;
  more.textContent = '';
  const {status, said} = await ask('/join/look', {code}).catch(() => ({status: 0, said: {}}));
  if (status !== 200) return failed(status, said), (again.hidden = false);
  if (said.here) return location.replace(said.url);
  show(said);
}
again.onclick = look;
form.onsubmit = async event => {
  event.preventDefault();
  const {status, said} = await ask('/join', {code, name: el('name').value}).catch(() => ({status: 0, said: {}}));
  if (status === 200) location.assign(said.url);
  else if (said.error === 'name') more.textContent = 'Enter your name.';
  else if (status === 409) show(said);
  else failed(status, said);
};
if (code) look();
else show({state: 'off'});
`;

const source = (text: string) => `'sha256-${createHash('sha256').update(text).digest('base64')}'`;
const POLICY = `default-src 'none'; style-src ${source(STYLE)}; script-src ${source(SCRIPT)}; connect-src 'self'; form-action 'none'; frame-ancestors 'none'; base-uri 'none'`;
const escaped = (text: string) => text.replace(/[&<>"']/g, c => `&#${c.charCodeAt(0)};`);

function page(res: ServerResponse, status: number, body: string) {
  res
    .writeHead(status, {'content-type': 'text/html; charset=utf-8', 'content-security-policy': POLICY})
    .end(
      `<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Paperboat</title><style>${STYLE}</style></head><body><main>${body}</main></body></html>`,
    );
}

const JOIN = `<h1 id="title">Paperboat</h1><p id="line"></p>
<form id="form" hidden><label for="name">Your name</label><input id="name" name="nickname" autocomplete="off" maxlength="30"><button>Join</button></form>
<p id="more" role="status"></p><button id="again" type="button" hidden>Try again</button><script>${SCRIPT}</script>`;

/** The same for every code, and for none. */
export const sendJoinPage = (res: ServerResponse) => page(res, 200, JOIN);

export const sendTakenOutPage = (res: ServerResponse, hub: string, by: string) =>
  page(
    res,
    401,
    `<h1>${escaped(hub)}</h1><p>${escaped(by)} has taken you out of this hub.</p><p>To come back, ask for a new invitation.</p>`,
  );
