// Use this hub (electron/hub-switch.ts): the hubs are listed once in a window that stays, which isn't made to wait for a
// second list. `electron` is stood in for, so the page's answer about unsaved work is given here.
import assert from 'node:assert/strict';
import {registerHooks} from 'node:module';
import {test} from 'node:test';

type Answer = (e: unknown, n: number) => void;
const answer: {leave?: Answer} = {};
(globalThis as {hubSwitchTest?: typeof answer}).hubSwitchTest = answer;
registerHooks({
  resolve(specifier, context, next) {
    if (specifier !== 'electron') return next(specifier, context);
    const stub = 'export const ipcMain = {on: (_, f) => (globalThis.hubSwitchTest.leave = f)}; export const dialog = {};';
    return {url: `data:text/javascript,${encodeURIComponent(stub)}`, shortCircuit: true};
  },
});
const {switching} = await import('../electron/hub-switch.ts');
type Windows = Parameters<typeof switching>[0];

const hubs = [{name: 'Furuta Lab', path: '/hubs/furuta'}];

/** A window on an app of this computer, or of a remote hub, and what the switch asks of the CLI and of the Launcher. */
function rig(remote?: {url: string; name: string}) {
  const calls: string[] = [];
  let done: (title: string) => void = () => {};
  const went = new Promise<string>(r => (done = r));
  let asked = 0;
  const window = {
    isDestroyed: () => false,
    once: () => {},
    webContents: {id: 1, getURL: () => 'http://127.0.0.1:5101/', send: (_: string, n: number) => (asked = n)},
  };
  const x = {
    cli: async (argv: string[]) => {
      calls.push(argv.slice(0, 2).join(' '));
      // what is installed is asked of this computer alone: any other app list waits on a network that hangs (paperboat#994)
      if (argv[0] === 'app' && argv[1] === 'list' && !argv.includes('--kept')) return new Promise(() => {});
      if (argv[1] === 'list') return argv[0] === 'app' ? [{name: 'malachite', label: 'Malachite', installed: true}] : hubs;
      return {id: 's1', url: 'http://127.0.0.1:5102/'};
    },
    savedHubs: () => [],
    remoteOf: () => remote,
    appIn: async () => 'malachite',
    move: () => done(''),
    open: (_url: string, title: string) => {
      done(title);
      return {isDestroyed: () => true, webContents: {on: () => {}, once: () => {}}};
    },
  } as unknown as Windows;
  return {
    calls,
    /** Chooses the hub, answers the page's question, and waits for the window to go: the title of a new one. */
    async use() {
      assert.equal(await switching(x).to(window as never, {kind: 'local', path: '/hubs/furuta'}, () => {}), null);
      answer.leave?.({sender: window.webContents, senderFrame: {}}, asked);
      return went;
    },
  };
}

test('between two hubs of this computer the hubs are listed once', {timeout: 5000}, async () => {
  const r = rig();
  await r.use();
  assert.deepEqual(
    r.calls.filter(c => c === 'hub list'),
    ['hub list'],
  );
});

test("from a remote hub the new window says the hub's name", {timeout: 5000}, async () => {
  const r = rig({url: 'https://hub.example.org/h/h1', name: 'Bench'});
  assert.equal(await r.use(), 'Malachite · Furuta Lab');
});
