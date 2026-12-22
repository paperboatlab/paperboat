// What a page in the Launcher's windows may ask of the system (electron/permissions.ts, main.ts's handlers).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {mayAsk} from '../electron/permissions.ts';

const ASKED = [
  'media',
  'display-capture',
  'geolocation',
  'notifications',
  'clipboard-read',
  'openExternal',
  'midi',
  'midiSysex',
  'pointerLock',
  'keyboardLock',
  'idle-detection',
  'window-management',
  'local-fonts',
  'persistent-storage',
  'screen-wake-lock',
  'fileSystem',
  'hid',
  'serial',
  'usb',
  'unknown',
  'one Electron adds later',
];
const local = ['http://127.0.0.1:5173/', 'http://localhost:8080/flow', 'file:///opt/Paperboat/resources/app/dist/index.html'];
const away = ['https://example.com/', 'http://127.0.0.1.example.com:80/', 'http://10.0.0.5:8080/', 'data:text/html,x', 'null', ''];

test('a remote hub’s page may only write the clipboard and fill the screen, whatever its address', () => {
  for (const url of [...away, ...local, undefined]) {
    for (const p of ASKED) assert.equal(mayAsk(p, url, true), false, `${p} for ${url}`);
    assert.equal(mayAsk('clipboard-sanitized-write', url, true), true);
    assert.equal(mayAsk('fullscreen', url, true), true);
  }
});

test('a local window’s page gets what it asks only when its address is this computer’s', () => {
  for (const p of ASKED) {
    for (const url of local) assert.equal(mayAsk(p, url, false), true, `${p} for ${url}`);
    for (const url of [...away, undefined]) assert.equal(mayAsk(p, url, false), false, `${p} for ${url}`);
  }
  assert.equal(mayAsk('clipboard-sanitized-write', 'https://example.com/', false), true);
});
