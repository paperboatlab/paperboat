// Screenshot and annotate in the Launcher: a page's getDisplayMedia gets only its own window, never an iframe's
// embedder, a foreign page, the screen or another window (electron/displayMedia.ts, main.ts's handler).
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {displayMediaGrant} from '../electron/displayMedia.ts';

const frame = (url: string, parent: unknown = null, destroyed = false) => ({url, parent, isDestroyed: () => destroyed});

test("an app's or the Launcher's own page gets its own frame", () => {
  const app = frame('http://127.0.0.1:5173/'), launcher = frame('file:///opt/Paperboat/resources/app/dist/index.html');
  assert.equal(displayMediaGrant(app), app);
  assert.equal(displayMediaGrant(launcher), launcher);
  const local = frame('http://localhost:8080/flow');
  assert.equal(displayMediaGrant(local), local);
});

test('an iframe, a foreign page, a gone or missing frame is refused', () => {
  assert.equal(displayMediaGrant(frame('http://127.0.0.1:5173/', frame('http://127.0.0.1:5173/'))), null);
  assert.equal(displayMediaGrant(frame('https://example.com/')), null);
  assert.equal(displayMediaGrant(frame('http://127.0.0.1.example.com:80/')), null);
  assert.equal(displayMediaGrant(frame('http://127.0.0.1:5173/', null, true)), null);
  assert.equal(displayMediaGrant(null), null);
});
