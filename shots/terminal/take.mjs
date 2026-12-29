// take.mjs <name> <columns> <rows> <keys file> <out folder>: runs `paperboat` in a terminal of that size (tmux), types
// what the keys file says, and draws the screen in a browser with no window, in the light and the dark theme, as
// <out>/<name>-{light,dark}.raw.png. `shots render <name>.scene.toml` then makes the two webp pictures of them.
// A line of the keys file is "seconds<TAB>tmux keys": wait, then send.
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import {createRequire} from 'node:module';

const require = createRequire(`${process.env.PBD_ENV}/shots/package.json`);
const {chromium} = require('playwright-core');
const [name, columns, rows, keys, out] = process.argv.slice(2);

const socket = `shots-${process.pid}`;
const tmux = (...args) => execFileSync('tmux', ['-L', socket, '-f', '/dev/null', ...args], {encoding: 'utf8'});
const sleep = s => new Promise(ok => setTimeout(ok, s * 1000));
tmux(
  'new-session',
  '-d',
  '-x',
  columns,
  '-y',
  rows,
  '-e',
  'TERM=xterm-256color',
  '-e',
  'COLORTERM=truecolor',
  `cd "$HOME"; paperboat; sleep 60`,
);
let screen;
try {
  for (const line of fs
    .readFileSync(keys, 'utf8')
    .split('\n')
    .filter(l => l && !l.startsWith('#'))) {
    const [wait, ...send] = line.split('\t');
    await sleep(Number(wait));
    if (send.length) tmux('send-keys', ...JSON.parse(send.join('\t')));
  }
  screen = tmux('capture-pane', '-e', '-N', '-p').replace(/\n$/, '').split('\n');
} finally {
  tmux('kill-server');
}

// paperboat's terminal interface has colours for a dark screen only, so the screen is dark in both themes, as the
// Launcher's Console is; the window around it follows the theme
const colours = [
  '#4a4a47',
  '#ff7b72',
  '#6fcf85',
  '#e3b341',
  '#79a9f5',
  '#d2a8ff',
  '#56d4dd',
  '#c9c9c4',
  '#8b8b85',
  '#ffa198',
  '#8fe3a2',
  '#f0c95c',
  '#9cc1ff',
  '#e0c2ff',
  '#83e6ee',
  '#ffffff',
];
const themes = {
  light: {bg: '#111111', fg: '#e6e6e3', frame: '#d0d0ca', bar: '#e7e7e2', dot: '#c2c2bb', c: colours},
  dark: {bg: '#111111', fg: '#e6e6e3', frame: '#383836', bar: '#222222', dot: '#444441', c: colours},
};

/** The colour of an index of the 256. */
function indexed(n, t) {
  if (n < 16) return t.c[n];
  if (n >= 232) {
    const v = 8 + (n - 232) * 10;
    return `rgb(${v},${v},${v})`;
  }
  const step = v => (v ? 55 + v * 40 : 0),
    m = n - 16;
  return `rgb(${step(Math.floor(m / 36))},${step(Math.floor(m / 6) % 6)},${step(m % 6)})`;
}

const esc = s => s.replace(/&/g, '&amp;').replace(/</g, '&lt;');

// a colour code of the terminal (SGR): the escape character, "[", numbers, "m"
const ESC = String.fromCharCode(27);
const SGR = new RegExp(`(${ESC}\\[[0-9;:]*m)`);
const ONE = new RegExp(`^${ESC}\\[([0-9;:]*)m$`);

/** The lines of the screen, with their SGR codes, as HTML. */
function html(lines, t) {
  let s = {};
  return lines
    .map(line =>
      line
        .split(SGR)
        .map(part => {
          const code = ONE.exec(part);
          if (code) {
            const n = code[1].split(/[;:]/).map(Number);
            for (let i = 0; i < n.length; i++) {
              const v = n[i];
              if (v === 0) s = {};
              else if (v === 1) s.bold = true;
              else if (v === 2) s.dim = true;
              else if (v === 4) s.under = true;
              else if (v === 7) s.inverse = true;
              else if (v === 22) s.bold = s.dim = false;
              else if (v === 24) s.under = false;
              else if (v === 27) s.inverse = false;
              else if (v === 39) delete s.fg;
              else if (v === 49) delete s.bg;
              else if (v >= 30 && v <= 37) s.fg = t.c[v - 30];
              else if (v >= 90 && v <= 97) s.fg = t.c[v - 82];
              else if (v >= 40 && v <= 47) s.bg = t.c[v - 40];
              else if (v >= 100 && v <= 107) s.bg = t.c[v - 92];
              else if (v === 38 || v === 48) {
                const colour = n[i + 1] === 5 ? indexed(n[i + 2], t) : `rgb(${n[i + 2]},${n[i + 3]},${n[i + 4]})`;
                i += n[i + 1] === 5 ? 2 : 4;
                s[v === 38 ? 'fg' : 'bg'] = colour;
              }
            }
            return '';
          }
          if (!part) return '';
          const fg = s.inverse ? (s.bg ?? t.bg) : s.fg,
            bg = s.inverse ? (s.fg ?? t.fg) : s.bg;
          const style = [
            fg && `color:${fg}`,
            bg && `background:${bg}`,
            s.bold && 'font-weight:500',
            s.dim && 'opacity:.6',
            s.under && 'text-decoration:underline',
          ]
            .filter(Boolean)
            .join(';');
          return style ? `<span style="${style}">${esc(part)}</span>` : esc(part);
        })
        .join(''),
    )
    .join('\n');
}

const fonts = `${process.env.PBD_ENV}/shots/node_modules/@paperboatlab/ui/src/fonts`;
const font = (file, weight) =>
  `@font-face{font-family:mono;font-weight:${weight};src:url(data:font/woff2;base64,${fs.readFileSync(`${fonts}/${file}`).toString('base64')})}`;
const browser = await chromium.launch({executablePath: process.env.SHOTS_CHROME});
try {
  for (const [theme, t] of Object.entries(themes)) {
    const page = await browser.newPage({viewport: {width: 1440, height: 900}, deviceScaleFactor: 2});
    await page.setContent(`<style>${font('ibm-plex-mono-400.woff2', 400)}${font('ibm-plex-mono-500.woff2', 500)}
body{margin:0}
#t{display:inline-block;background:${t.bg};border:1px solid ${t.frame};border-radius:10px;overflow:hidden}
#b{height:28px;background:${t.bar};display:flex;align-items:center;gap:7px;padding-left:12px}
#b i{width:11px;height:11px;border-radius:50%;background:${t.dot}}
pre{margin:0;padding:12px 16px;font:13px/18px mono,monospace;color:${t.fg};width:${columns}ch}
pre span{display:inline-block;height:18px;vertical-align:top}</style>
<div id="t"><div id="b"><i></i><i></i><i></i></div><pre>${html(screen, t)}</pre></div>`);
    await page.evaluate(() => document.fonts.ready);
    await page.locator('#t').screenshot({path: `${out}/${name}-${theme}.raw.png`, scale: 'device', omitBackground: true});
    await page.close();
  }
} finally {
  await browser.close();
}
