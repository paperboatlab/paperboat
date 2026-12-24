// Where a remote hub's page may send a request (electron/remote-reach.ts, main.ts's handler).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {mayReach} from '../electron/remote-reach.ts';

const HUB = ['https://hub.example.org/h/lab'];
const NEARBY = [
  'http://127.0.0.1:5173/',
  'http://127.1/',
  'http://2130706433/',
  'http://0.0.0.0:80/',
  'http://localhost:8080/',
  'http://LOCALHOST./',
  'http://app.localhost:80/',
  'http://[::1]:80/',
  'http://[::]/',
  'http://[::ffff:127.0.0.1]/',
  'http://[::ffff:192.168.1.1]/',
  'ws://127.0.0.1:5173/',
  'http://10.1.2.3/',
  'http://172.16.0.1/',
  'http://172.31.255.255/',
  'http://192.168.1.1/',
  'http://169.254.1.1/',
  'http://100.64.0.1/',
  'http://[fd00::1]/',
  'http://[fe80::1]/',
  'http://nas/',
  'http://printer.local/',
];
const AWAY = [
  'https://example.org/',
  'http://8.8.8.8/',
  'http://172.32.0.1/',
  'http://100.128.0.1/',
  'http://192.169.0.1/',
  'http://[2001:db8::1]/',
  'http://127.0.0.1.example.org/',
];

test('nothing goes to this computer or the local network', () => {
  for (const url of NEARBY) assert.equal(mayReach(url, HUB), false, url);
  for (const url of AWAY) assert.equal(mayReach(url, HUB), true, url);
});

test("the hub's own address is reached, wherever it is", () => {
  assert.equal(mayReach('https://hub.example.org/h/lab/malachite/', HUB), true);
  assert.equal(mayReach('wss://hub.example.org/h/lab/station/ws', HUB), true);
  const home = ['https://192.168.1.5:8443/h/lab'];
  assert.equal(mayReach('wss://192.168.1.5:8443/h/lab/ws', home), true);
  assert.equal(mayReach('https://192.168.1.5/h/lab/', home), false); // another port: another service
  assert.equal(mayReach('http://127.0.0.1:5173/', home), false);
  const local = ['http://127.0.0.1:30470/h/dev'];
  assert.equal(mayReach('http://127.0.0.1:30470/h/dev/malachite/', local), true);
  assert.equal(mayReach('http://localhost:30470/h/dev/malachite/', local), false);
});

test('an address with no server: what the page holds itself passes, a file of this computer does not', () => {
  assert.equal(mayReach('data:image/png;base64,iVBORw0KGgo=', HUB), true);
  assert.equal(mayReach('about:blank', HUB), true);
  assert.equal(mayReach('blob:https://hub.example.org/6b8a1c0e-1f2d-4c55-9a0e-0d6c2b1e9f10', HUB), true);
  assert.equal(mayReach('blob:http://127.0.0.1:30470/6b8a1c0e', ['http://127.0.0.1:30470/h/dev']), true);
  assert.equal(mayReach('blob:http://127.0.0.1:5173/6b8a1c0e', HUB), false); // another's
  assert.equal(mayReach('blob:null/6b8a1c0e', HUB), false);
  assert.equal(mayReach('file:///etc/hostname', HUB), false);
  assert.equal(mayReach('file://nas.example.org/share/x', HUB), false); // a host does not make it a server's
});
