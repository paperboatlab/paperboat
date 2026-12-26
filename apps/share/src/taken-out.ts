// What somebody who was taken out of a hub reads when they open it. What a hub or a person is called is only ever text.
import {createHash} from 'node:crypto';
import type {ServerResponse} from 'node:http';

const STYLE = `
:root{color-scheme:light dark}
body{font:15px/1.5 system-ui,sans-serif;margin:0;min-height:100vh;display:grid;place-content:center;text-align:center}
main{display:grid;gap:8px;width:min(320px,90vw)}`;

const POLICY = `default-src 'none'; style-src 'sha256-${createHash('sha256').update(STYLE).digest('base64')}'; frame-ancestors 'none'; base-uri 'none'`;
const escaped = (text: string) => text.replace(/[&<>"']/g, c => `&#${c.charCodeAt(0)};`);

export const sendTakenOutPage = (res: ServerResponse, hub: string, by: string) =>
  res
    .writeHead(401, {'content-type': 'text/html; charset=utf-8', 'content-security-policy': POLICY})
    .end(
      `<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Paperboat</title><style>${STYLE}</style></head><body><main><h1>${escaped(hub)}</h1><p>${escaped(by)} has taken you out of this hub.</p><p>To come back, ask for a new invitation.</p></main></body></html>`,
    );
