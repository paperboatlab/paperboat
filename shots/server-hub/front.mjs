// front.mjs <dir> <port>: https on 127.0.0.1:<port>, handed to the share's socket as Tailscale hands a request on
import {execFileSync} from 'node:child_process';
import {readFileSync} from 'node:fs';
import http from 'node:http';
import https from 'node:https';

const [dir, port] = process.argv.slice(2);
const host = 'furuta-lab.tail1234.ts.net';
execFileSync(
  'openssl',
  [
    'req',
    '-x509',
    '-newkey',
    'rsa:2048',
    '-nodes',
    '-days',
    '2',
    '-subj',
    `/CN=${host}`,
    '-keyout',
    `${dir}/key.pem`,
    '-out',
    `${dir}/cert.pem`,
  ],
  {stdio: 'ignore'},
);
const socketPath = () => JSON.parse(readFileSync(`${dir}/tailnet/serve.json`)).Web[`${host}:443`].Handlers['/'].Proxy.slice('unix:'.length);
const options = req => ({
  socketPath: socketPath(),
  path: req.url,
  method: req.method,
  headers: {...req.headers, host: 'localhost', 'x-forwarded-host': host, 'x-forwarded-proto': 'https', 'x-forwarded-for': '203.0.113.7'},
});
const server = https.createServer({key: readFileSync(`${dir}/key.pem`), cert: readFileSync(`${dir}/cert.pem`)}, (req, res) => {
  const on = http.request(options(req), got => {
    res.writeHead(got.statusCode, got.headers);
    got.pipe(res);
  });
  on.on('error', () => res.writeHead(502).end());
  req.pipe(on);
});
server.on('upgrade', (req, socket, head) => {
  const on = http.request(options(req));
  on.on('upgrade', (got, there, rest) => {
    socket.write(`HTTP/1.1 101 Switching Protocols\r\n${got.rawHeaders.reduce((t, v, i) => t + v + (i % 2 ? '\r\n' : ': '), '')}\r\n`);
    if (rest.length) socket.write(rest);
    if (head.length) there.write(head);
    there.pipe(socket).pipe(there);
    there.on('error', () => socket.destroy());
    socket.on('error', () => there.destroy());
  });
  on.on('response', () => socket.destroy());
  on.on('error', () => socket.destroy());
  on.end();
});
server.listen(Number(port), '127.0.0.1');
