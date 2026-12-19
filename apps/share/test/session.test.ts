import {test} from 'node:test';
import assert from 'node:assert/strict';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {once} from 'node:events';
import {gateway} from '../src/gateway.ts';

async function start(t: import('node:test').TestContext, lifetime?: number) {
  const host = '127.0.0.1';
  const revoked: string[] = [];
  async function backend() {
    const server = http
      .createServer((req, res) => {
        if (req.url === '/_paperboat/revoke') {
          revoked.push(String(req.headers['x-paperboat-gateway']));
          res.end();
          return;
        }
        if (req.url === '/events') {
          res.writeHead(200).write('hello');
          return;
        }
        res.end(JSON.stringify(req.headers));
      })
      .listen(0, host);
    await once(server, 'listening');
    t.after(() => {
      server.closeAllConnections();
      server.close();
    });
    return (server.address() as AddressInfo).port;
  }
  const code = 'j'.repeat(25);
  const make = async (id: string) => ({
    id,
    name: 'Research <Lab>',
    token: id.repeat(32),
    ports: {malachite: await backend(), simplicial: await backend()},
    readCode: () => code,
  });
  const a = await make('a'),
    b = await make('b');
  const probe = http.createServer().listen(0, host);
  await once(probe, 'listening');
  const port = (probe.address() as AddressInfo).port;
  probe.close();
  await once(probe, 'close');
  const origin = 'http://' + host + ':' + port;
  const server = gateway([a, b], origin, lifetime).listen(port, host);
  await once(server, 'listening');
  t.after(() => {
    server.closeAllConnections();
    server.close();
  });
  const base = origin + '/h/a';
  const post = (path: string, body: URLSearchParams, cookie = '') =>
    fetch(base + path, {method: 'POST', headers: {origin, cookie}, body, redirect: 'manual'});
  const login = async () => {
    const page = await fetch(base + '/simplicial/?open=Private.psf', {headers: {accept: 'text/html'}});
    assert.equal(page.status, 401);
    const html = await page.text();
    assert.match(html, /Research &lt;Lab&gt;/);
    assert.doesNotMatch(html, /Private.psf|<script/);
    const next = html.match(/name="next" value="([^"]+)"/)?.[1];
    assert.ok(next);
    const reply = await post('/auth/sign-in', new URLSearchParams({name: 'Ada', code, next}));
    assert.equal(reply.status, 303);
    assert.equal(reply.headers.get('location'), '/h/a/simplicial/?open=Private.psf');
    return reply.headers.get('set-cookie')!.split(';')[0];
  };
  return {origin, base, login, post, a, revoked};
}
test('a private return link and a single authenticated identity in both apps', async t => {
  const {base, origin, login, post} = await start(t);
  const cookie = await login();
  const headers = {cookie, 'x-paperboat-person-id': 'forged', 'x-paperboat-gateway': 'wrong'};
  const first = (await (await fetch(base + '/malachite/', {headers})).json()) as Record<string, string>;
  const second = (await (await fetch(base + '/simplicial/', {headers})).json()) as Record<string, string>;
  for (const key of ['person-id', 'person-color', 'session-id', 'person-name'])
    assert.equal(first['x-paperboat-' + key], second['x-paperboat-' + key]);
  assert.equal(first['x-paperboat-person-name'], 'Ada');
  assert.notEqual(first['x-paperboat-person-id'], 'forged');
  assert.equal(first.cookie, undefined);
  assert.equal((await fetch(origin + '/h/b/malachite/', {headers})).status, 401);
  assert.equal((await fetch(base + '/malachite/_paperboat/revoke', {headers})).status, 403);
  assert.equal((await fetch(base + '/auth/sign-out', {method: 'POST', headers: {cookie, origin: 'https://other.invalid'}})).status, 403);
  assert.equal((await post('/auth/sign-out', new URLSearchParams(), cookie)).status, 303);
  for (const app of ['malachite', 'simplicial']) assert.equal((await fetch(base + '/' + app + '/', {headers})).status, 401);
});
test('rotation closes active streams and notifies both backends', async t => {
  const {base, a, login, revoked} = await start(t);
  const cookie = await login();
  const stream = await fetch(base + '/malachite/events', {headers: {cookie}, signal: AbortSignal.timeout(5000)});
  a.readCode = () => 't'.repeat(25);
  assert.equal((await fetch(base + '/simplicial/', {headers: {cookie}})).status, 401);
  await assert.rejects(stream.text(), /terminated|closed/);
  for (let i = 0; i < 50 && revoked.length !== 2; i++) await new Promise(r => setTimeout(r, 10));
  assert.deepEqual(revoked, [a.token, a.token]);
});
test('expired sessions cannot access either app', async t => {
  const {base, login} = await start(t, 1);
  const cookie = await login();
  await new Promise(r => setTimeout(r, 10));
  for (const app of ['malachite', 'simplicial']) assert.equal((await fetch(base + '/' + app + '/', {headers: {cookie}})).status, 401);
});
test('a wrong code grants no session and never echoes the code', async t => {
  const {post} = await start(t);
  const r = await post('/auth/sign-in', new URLSearchParams({name: 'Ada', code: 'WRONGSECRET', next: '//outside.invalid'}));
  assert.equal(r.status, 401);
  assert.equal(r.headers.has('set-cookie'), false);
  assert.doesNotMatch(await r.text(), /WRONGSECRET|outside.invalid/);
});
