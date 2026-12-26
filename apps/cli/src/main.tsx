// `paperboat` on a terminal: the C++ CLI execs `node share/paperboat/cli/main.js` with PAPERBOAT_BIN set.

import {render} from 'ink';
import {appendFileSync, mkdirSync, readFileSync, writeFileSync} from 'node:fs';
import {join} from 'node:path';
import {cliTransport, createClient} from '@paperboat/client';
import {App, type About} from './App.tsx';
import {lightGround} from './ground.ts';
import {setGround, useGlyphs} from './theme.ts';

const KEEP = 1000;
// what this TUI's CLI tells paperboatd a package change came from (pb#258): "a terminal" in the bell, and the TUI
// knows its own changes from another terminal's
const from = `tui:${process.pid}`;
const client = createClient(cliTransport(undefined, {...process.env, PAPERBOAT_FROM: from}));
const [about] = await Promise.all([
  cliTransport()
    .call(['about'])
    .then(a => a as About)
    .catch(() => null),
  client.refresh(),
]);
// asked last: a terminal that is slow to answer is left in raw mode, and the screen takes it on right below
setGround(await lightGround());

// History between runs: <home>/history, one line each, the newest KEEP (trimmed when it doubles).
const file = about?.home ? join(about.home, 'history') : null;
let history: string[] = [];
try {
  history = file ? readFileSync(file, 'utf8').split('\n').filter(Boolean) : [];
  if (file && history.length > 2 * KEEP) writeFileSync(file, (history = history.slice(-KEEP)).join('\n') + '\n');
} catch {}
const keep = (line: string) => {
  try {
    mkdirSync(about!.home!, {recursive: true});
    appendFileSync(file!, line + '\n');
  } catch {}
};

// biome-ignore lint/correctness/useHookAtTopLevel: useGlyphs isn't a React hook: it asks whether the terminal draws glyphs
const glyphs = useGlyphs();
render(
  <App
    client={client}
    about={about}
    cwd={process.cwd()}
    glyphs={glyphs}
    history={history.slice(-KEEP)}
    onHistory={file ? keep : undefined}
    from={from}
  />,
  {exitOnCtrlC: false},
);
