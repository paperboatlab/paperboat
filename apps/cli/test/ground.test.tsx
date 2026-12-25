import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {readFileSync} from 'node:fs';
import {createRequire} from 'node:module';
import {test} from 'node:test';
import {fileURLToPath} from 'node:url';
import type {TERMINAL_TOKENS} from '@paperboatlab/ui/palette';
import {fromColorFgBg, replied} from '../src/ground.ts';
import {LIGHT, LIGHT_ACCENTS} from '../src/theme.ts';

test('a terminal says its background: white is light, black and a dark blue are not', () => {
  assert.equal(replied('\x1b]11;rgb:ffff/ffff/ffff\x07'), true);
  assert.equal(replied('\x1b]11;rgb:fd/f6/e3\x1b\\\x1b[?62c'), true); // Solarized light, two digits
  assert.equal(replied('\x1b]11;rgb:0000/0000/0000\x07'), false);
  assert.equal(replied('\x1b]11;rgb:0000/2b2b/3636\x1b\\'), false);
  assert.equal(replied('\x1b[?62c'), null);
});

test('COLORFGBG: the last number is the background', () => {
  assert.deepEqual(['0;15', '0;default;15', '0;7', '15;0', '7;8'].map(fromColorFgBg), [true, true, true, false, false]);
  assert.deepEqual([undefined, '', 'default;default', '0;200'].map(fromColorFgBg), [null, null, null, null]);
});

test("the light colours are tokens.css's light theme", () => {
  const css = readFileSync(createRequire(import.meta.url).resolve('@paperboatlab/ui/tokens.css'), 'utf8').replace(/\/\*[\s\S]*?\*\//g, '');
  const light = new Map<string, string>();
  for (const [, block] of css.matchAll(/^:root\s*\{([^}]*)\}/gm))
    for (const [, name, value] of block.matchAll(/(--[\w-]+)\s*:\s*([^;]+);/g)) light.set(name, value.trim());
  const value = (name: string): string => {
    const v = light.get(name) ?? '';
    const to = /^var\((--[\w-]+)\)$/.exec(v);
    return to ? value(to[1]) : v;
  };
  // the roles whose light token isn't the dark one's: a screen is black in both themes, a light terminal is not one
  const tokens: Record<keyof typeof TERMINAL_TOKENS, string> = {
    text: '--text',
    muted: '--text-muted',
    screen: '--surface-raised',
    line: '--line-strong',
    band: '--surface-ground',
    danger: '--danger-text',
    shade: '--grey-500',
  };
  for (const [role, token] of Object.entries(tokens)) assert.equal(LIGHT[role as keyof typeof tokens], value(token), role);
  const accents = {
    paperboat: '--slate-700',
    simplicial: '--vermilion-700',
    articula: '--blue-700',
    julix: '--purple-600',
    malachite: '--green-700',
  };
  for (const [app, token] of Object.entries(accents)) assert.equal(LIGHT_ACCENTS[app as keyof typeof accents], value(token), app);
});

// The real start, on a real terminal (a pty): the TUI asks, the pty answers as `reply` says, and the first frame comes.
const PTY = `
import os, pty, select, sys, time
reply = sys.argv[1].encode().decode('unicode_escape').encode()
pid, fd = pty.fork()
if pid == 0:
    os.execvp(sys.argv[2], sys.argv[2:])
out, asked, end = b'', False, time.time() + 60
while time.time() < end and b'for commands' not in out:
    if select.select([fd], [], [], 0.05)[0]:
        try:
            out += os.read(fd, 65536)
        except OSError:
            break
    if not asked and b'\\x1b]11;?' in out:
        asked = True
        os.write(fd, reply)
os.kill(pid, 9)
sys.stdout.buffer.write(out)
`;
function start(reply: string, env: Record<string, string> = {}) {
  const main = fileURLToPath(new URL('../src/main.tsx', import.meta.url));
  const r = spawnSync('python3', ['-c', PTY, reply, process.execPath, '--import', 'tsx', main], {
    cwd: fileURLToPath(new URL('..', import.meta.url)),
    env: {...process.env, COLORFGBG: '', ...env, FORCE_COLOR: '3', PAPERBOAT_BIN: '/nonexistent/paperboat', TERM: 'xterm-256color'},
    encoding: 'utf8',
    timeout: 90_000,
  });
  assert.equal(r.status, 0, r.stderr);
  assert.match(r.stdout, /for commands/);
  return r.stdout;
}
const ink = (hex: string) => `38;2;${[1, 3, 5].map(i => parseInt(hex.slice(i, i + 2), 16)).join(';')}m`;

test('the TUI on a light terminal draws in dark ink, on a dark or silent one in paper white', () => {
  const light = ink(LIGHT.text);
  const dark = ink('#f2f2ee');
  const onWhite = start('\\x1b]11;rgb:ffff/ffff/ffff\\x07\\x1b[?62c');
  assert.ok(onWhite.includes(light) && !onWhite.includes(dark), 'a white background');
  const onBlack = start('\\x1b]11;rgb:0000/0000/0000\\x07\\x1b[?62c', {COLORFGBG: '0;15'});
  assert.ok(onBlack.includes(dark) && !onBlack.includes(light), 'a black background, whatever COLORFGBG says');
  assert.ok(start('\\x1b[?62c', {COLORFGBG: '0;15'}).includes(light), 'no background said: COLORFGBG');
  const silent = start('');
  assert.ok(silent.includes(dark) && !silent.includes(light), 'neither: dark');
});
