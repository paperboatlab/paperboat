// One loopback listener per shared hub. Backends have dedicated private ports and
// must reject a direct browser request before we send them any participant data.
// `main <hub folder> [--run-code]` shares one hub for as long as it runs; `main --serve [--terminal]` is the service
// (service.ts).
import {once} from 'node:events';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import {gateway} from './gateway.ts';
import {HubShare} from './hub-share.ts';
import {appsLog, say} from './say.ts';
import {serve} from './service.ts';
import {takeBindings} from './station.ts';

const host = '127.0.0.1';
// The settings that let guests run code are gone: only `paperboat share --run-code` does, in Julix and in Malachite's
// cells: no setting, hub file or request does. They are taken out of what the apps are given. Simplicial's server is told
// of the flag too, for what a guest does there that builds code.
function takeGone() {
  const list = process.env.PAPERBOAT_SHARE_JULIX,
    cells = process.env.PAPERBOAT_SHARE_CELLS;
  delete process.env.PAPERBOAT_SHARE_JULIX;
  delete process.env.PAPERBOAT_SHARE_CELLS;
  if (cells !== undefined)
    say.error('PAPERBOAT_SHARE_CELLS is gone: only --run-code lets guests run code, any code on this computer. Unset it.');
  if (list !== undefined)
    say.error(
      'Julix is not shared: the script list is gone. Unset PAPERBOAT_SHARE_JULIX to share the whole hub, and add --run-code only if guests may run any code on this computer.',
    );
  return {julix: list === undefined};
}

async function start() {
  const root = process.argv[2];
  const port = Number(process.env.PAPERBOAT_SHARE_PORT ?? 30470);
  const stations = takeBindings(process.env);
  const {julix} = takeGone();
  const runCode = process.argv.slice(3).includes('--run-code');
  let stopping = false;
  const stop = (status: number) => {
    if (stopping) return;
    stopping = true;
    void share.close().then(() => process.exit(status));
  };
  const share: HubShare = new HubShare(root, {
    runCode,
    codeRuns: runCode,
    developerCode: true,
    stations,
    julix,
    port,
    fault: (program, how) => {
      // without a line the share would be gone, and nobody would know why
      if (!stopping) {
        say.error('paperboat share: ' + program + ' ' + how + ', so the share stops.');
        if (appsLog) say.error('What the apps printed is in ' + appsLog);
      }
      stop(1);
    },
  });
  process.once('SIGTERM', () => stop(0));
  process.once('SIGINT', () => stop(0));
  try {
    const {hub, code, codeFile, live, door} = await share.open();
    // held first: with port 0 the system picks one, and the address is known only then
    const held = http.createServer().listen(port, host);
    await once(held, 'listening');
    const origin = 'http://' + host + ':' + (held.address() as AddressInfo).port;
    const server = gateway([hub], origin);
    server.listen(held);
    door?.open({live, ...server.door(hub.id)});
    say.log('Shared hub', origin + '/h/' + hub.id + '/');
    if (runCode) {
      say.log('Running code is on: anyone who signs in can run any code on this computer, as your user.');
      say.log('Give the code only to people you trust with this computer.');
    }
    say.log('Developer code', say.terminal ? code : 'in ' + codeFile);
  } catch (error) {
    fail(error as Error);
    stop(1);
  }
}

function fail(error: Error) {
  say.error('paperboat share:', error.message);
}

// what ends the process unasked would be in the log alone
if (appsLog) process.on('uncaughtExceptionMonitor', fail);

(process.argv[2] === '--serve' ? serve(process.argv[3] === '--terminal') : start()).catch(error => {
  fail(error as Error);
  process.exit(1);
});
