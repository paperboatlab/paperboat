// stand.mjs <dir>: the stand-ins of Paperboat's tests for Tailscale in <dir>/tailnet/bin, and for systemd two that say no
import {chmodSync, writeFileSync} from 'node:fs';
import {tailnet} from '../../apps/share/test/tailnet.ts';

const dir = process.argv[2];
tailnet(dir);
writeFileSync(`${dir}/tailnet/node.json`, JSON.stringify({name: 'furuta-lab'}));
// only the Tailscale stand-ins: containers keep the computer's unshare and mount
for (const name of ['systemctl', 'loginctl']) {
  writeFileSync(`${dir}/tailnet/bin/${name}`, '#!/bin/sh\nexit 1\n');
  chmodSync(`${dir}/tailnet/bin/${name}`, 0o755);
}
