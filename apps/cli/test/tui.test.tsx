import assert from 'node:assert/strict';
import {test} from 'node:test';
import {render} from 'ink-testing-library';
import {createClient, fakeTransport, CliError, type Job, type State, emptyState} from '@paperboat/client';
import {App} from '../src/App.tsx';
import {plain} from '../src/grid.ts';
import {markLines} from '../src/mark.ts';
import {PACKAGES_KEYS} from '../src/packages.ts';
import {spinner} from '../src/theme.ts';
import {asSlash, jobLines} from '../src/views.ts';

const help = [
  {id: 'app.list', name: 'app list', args: '', desc: 'The apps', group: 'Apps', app: '', alias: ['apps'], tui: false},
  {id: 'app.open', name: 'app open', args: '<app> [<folder>]', desc: 'Open an app', group: 'Apps', app: '', alias: [], tui: false},
  {id: 'paperboat.clear', name: 'clear', args: '', desc: 'Clear', group: 'Paperboat', app: '', alias: [], tui: true},
];
const apps = [
  {
    name: 'malachite',
    label: 'Malachite',
    description: 'Engineering notebook',
    installed: {version: '0.1.0', from: ''},
    sessions: 0,
    runtimes: ['julia@1.11'],
    repo: '',
  },
];
const about = {paperboat: '0.2.0', channel: 'release', daemon: null};
const tick = (ms = 50) => new Promise(r => setTimeout(r, ms));
/** Until the frame matches (a loaded machine is slow), then the frame. */
async function until(frame: () => string | undefined, re: RegExp, ms = 5000) {
  for (const end = Date.now() + ms; Date.now() < end && !re.test(frame() ?? ''); ) await tick(25);
  return frame() ?? '';
}
const text = (lines: ReturnType<typeof jobLines>) => lines.map(plain).join('\n');

async function tui(history: string[] = [], onHistory?: (l: string) => void) {
  const t = fakeTransport({
    help,
    'app list': apps,
    'session list': [],
    'app open': (argv: string[], _l: unknown, json?: boolean) => {
      if (argv[2] !== 'malachite') throw new CliError(`no app named ${argv[2]} in the registry; paperboat app list shows them`, 2);
      return json ? {} : 'started malachite-30474 on /hub · http://127.0.0.1:30474/\n';
    },
  });
  const client = createClient(t);
  await client.refresh();
  const r = render(<App client={client} about={about} cwd="/hub" glyphs={false} history={history} onHistory={onHistory} />);
  await tick();
  return {...r, t};
}

test('the mark: five rows of half blocks, the hull full width', () => {
  const m = markLines().map(plain);
  assert.equal(m.length, 5);
  assert.equal(m[3], '▄▄▄▄▄▄▄▄▄▄▄▄▄▄');
});

test('the spinner: Paperboat Glyphs, or the fallback turning every third frame', () => {
  assert.equal(spinner(0, true), '');
  assert.equal(spinner(6, true), '');
  assert.deepEqual(
    [0, 3, 6, 9, 12, 15].map(f => spinner(f, false)),
    ['■', '◩', '◪', '◆', '◈', '■'],
  );
});

test('the CLI hints read as TUI commands', () => {
  assert.equal(asSlash('installed malachite · paperboat app open malachite'), 'installed malachite · /app open malachite');
  assert.equal(asSlash('no command · `paperboat app install x` adds it'), 'no command · /app install x adds it');
});

test('views: the apps table, a failure in red with what to install', () => {
  const s: State = {...emptyState(), commands: help};
  const job = (p: Partial<Job>): Job => ({id: 1, line: '', command: '', state: 'done', output: [], started: 0, ...p});
  const t = text(jobLines(job({command: 'app.list', result: apps}), s, 80));
  assert.match(t, /┌ Apps ─+ 1 ┐/);
  assert.match(t, /Malachite {2,}0\.1\.0 {2,}installed {2,}Engineering notebook/);
  const f = text(jobLines(job({state: 'failed', error: "no command 'run'", app: 'simplicial'}), s, 80));
  assert.equal(f, "✗ no command 'run'\n  /app install simplicial adds it");
  assert.equal(text(jobLines(job({command: 'paperboat.channel', result: 'beta\n'}), s, 80)), '✓ beta');
});

test('the TUI: banner, the menu from the registry, a command run as the CLI words', async () => {
  const {lastFrame, stdin, t, unmount} = await tui();
  assert.match(lastFrame()!, /Paperboat 0\.2\.0/);
  assert.match(lastFrame()!, /release channel · \/hub/);
  stdin.write('/app o');
  await tick();
  assert.match(lastFrame()!, /app open <app> \[<folder>\] +Open an app/);
  stdin.write('\t');
  await tick();
  assert.match(lastFrame()!, /› \/app open /);
  stdin.write('mal');
  await tick();
  assert.match(lastFrame()!, /malachite +installed/); // the argument's values with their state
  stdin.write('\t');
  await tick();
  stdin.write('\r');
  assert.match(await until(lastFrame, /✓ started/), /✓ started malachite-30474 on \/hub · http:\/\/127\.0\.0\.1:30474\//);
  assert.ok(t.calls.includes('app open malachite'));
  unmount();
});

test('the TUI: a failure, then history', async () => {
  const {lastFrame, stdin, unmount} = await tui();
  for (const ch of 'app open nope') stdin.write(ch);
  stdin.write('\r');
  assert.match(await until(lastFrame, /✗/), /✗ no app named nope in the registry; \/app list shows them/);
  stdin.write('\x1b[A'); // ↑
  await tick();
  assert.match(lastFrame()!, /› \/app open nope/);
  unmount();
});

test('the TUI: history from earlier runs, Ctrl+R search, new lines kept', async () => {
  const kept: string[] = [];
  const {lastFrame, stdin, t, unmount} = await tui(['/app open malachite', '/apps', '/session list'], l => kept.push(l));
  assert.match(await until(lastFrame, /\? keys/), /\? keys · Ctrl C twice quits/); // the keys as the registry writes them (pb#687)
  stdin.write('\x12'); // Ctrl+R
  for (const ch of 'mal') stdin.write(ch);
  assert.match(await until(lastFrame, /search mal/), /search mal .*\/app open malachite/);
  assert.match(lastFrame()!, /Ctrl R older · Enter runs · Tab edits · Esc cancels/);
  stdin.write('\x12'); // older: none, stays on the only match
  for (const ch of 'xyz') stdin.write(ch);
  assert.match(await until(lastFrame, /no match/), /search malxyz .*no match/);
  stdin.write('\x1b'); // Esc gives the line back
  await tick();
  assert.doesNotMatch(lastFrame()!, /search/);
  stdin.write('\x12');
  for (const ch of 'op') stdin.write(ch);
  assert.match(await until(lastFrame, /search op /), /\/app open malachite/);
  stdin.write('\r');
  await until(lastFrame, /started malachite/);
  assert.deepEqual(kept, ['/app open malachite']); // a repeat of the newest line isn't kept twice
  assert.ok(t.calls.some(c => c.startsWith('app open malachite')));
  unmount();
});

test('the TUI: a paste with Enter in it runs each line', async () => {
  const {lastFrame, stdin, t, unmount} = await tui();
  stdin.write('/app open malachite\r/apps\r');
  const f = await until(lastFrame, /› \/apps[\s\S]*Malachite/);
  assert.match(f, /› \/app open malachite\n.*started malachite[\s\S]*› \/apps\n/);
  assert.ok(t.calls.some(c => c.startsWith('app open malachite')));
  unmount();
});

// ── /packages (pb#258) ──

const pkgStatus = {
  packages: [
    {
      name: 'control',
      version: '0.3.0',
      source: 'index:lab control@0.3.0',
      installed: '2026-12-06T10:00:00Z',
      dependencies: {},
      description: 'Control design',
      addons: [
        {
          kind: 'toolkit',
          name: 'control',
          version: '0.3.0',
          state: 'installed',
          owner: 'control',
          owners: ['control'],
          by: 'package',
          source: '',
          goes_to: {by: 'simplicial', label: 'Simplicial'},
        },
      ],
      pinned_by: null,
      yours: true,
      used_by: [],
    },
    {
      name: 'julixplot',
      version: '0.4.1',
      source: 'index:lab julixplot@0.4.1',
      installed: '2026-12-06T10:00:00Z',
      dependencies: {},
      description: 'Plots for Julix',
      addons: [
        {
          kind: 'julia-package',
          name: 'JulixPlot',
          version: '0.4.1',
          state: 'installed',
          owner: 'julixplot',
          owners: ['julixplot'],
          by: 'package',
          source: '',
          goes_to: {by: 'runtime julia', label: 'julia 1.11 runtime'},
        },
      ],
      pinned_by: {app: 'julix', label: 'Julix', version: '0.9.2'},
      yours: false,
      used_by: [{app: 'julix', label: 'Julix'}],
    },
  ],
  loose: [],
  waiting: [],
  kinds: [{kind: 'toolkit', by: 'simplicial', label: 'Toolkits', version: '0.4.0'}],
};
const pkgIndex = [
  {
    name: 'control',
    version: '0.3.1',
    description: 'Control design',
    index: 'lab',
    paid: false,
    shadowed: false,
    addons: [{kind: 'toolkit', name: 'control', provides: ['lqr']}],
  },
  {name: 'julixplot', version: '0.4.1', description: 'Plots for Julix', index: 'lab', paid: false, shadowed: false, addons: []},
  {
    name: 'robotics-lab',
    version: '0.5.0',
    description: 'Kinematics and an LQR balance demo',
    index: 'lab',
    paid: false,
    shadowed: false,
    addons: [{kind: 'example', name: 'lqr-balance', provides: []}],
  },
];

async function packagesTui(daemon = false, doctor: object = {problems: [], fixed: []}) {
  const runs = {up: daemon}; // whether paperboatd runs, as `about` says: a test can start it later
  const t = fakeTransport({
    about: () => ({...about, daemon: runs.up ? {version: '0.2.0', runtimes: 1} : null}),
    help: [
      ...help,
      {
        id: 'paperboat.packages',
        name: 'packages',
        args: '',
        desc: 'The packages you have',
        group: 'Paperboat',
        app: '',
        alias: [],
        tui: true,
      },
    ],
    'app list': apps,
    'session list': [],
    'package status': pkgStatus,
    'package search': pkgIndex,
    'package doctor': doctor,
    'package install': (argv: string[]) => {
      // the resolve check's refusal, as the job has it: the CLI's progress line, then its own after `paperboat: `, then
      // the resolver's (pb#323)
      throw new CliError(
        `checking RigidBodyDynamics against your packages (julia)…\npaperboat: ${argv[2]} 0.5.0 was not installed: RigidBodyDynamics can't be installed: it conflicts with your packages, or can't be resolved; ` +
          'nothing was changed:\nRigidBodyDynamics needs StaticArrays 2; you have 1.9 (from control)',
        1,
      );
    },
    'package update': 'updated control to 0.3.1\n',
  });
  const client = createClient(t);
  await client.refresh();
  const r = render(
    <App
      client={client}
      about={{...about, daemon: daemon ? {version: '0.2.0', runtimes: 1} : null}}
      cwd="/hub"
      glyphs={false}
      from="tui:1"
    />,
  );
  await tick();
  return {...r, t, runs};
}

/** Every line of the view inside its frame: one width, a border at each end. */
function framed(f: string) {
  const all = f.split('\n');
  const box = all.slice(all.findIndex(l => l.startsWith('╭─ Packages')));
  const lines = box.slice(0, box.findIndex(l => l.startsWith('╰')) + 1);
  assert.ok(lines.length > 4, 'no Packages view');
  const w = [...lines[0]].length;
  for (const l of lines) {
    assert.equal([...l].length, w, `a line of another width: ${l}`);
    assert.match(l, /^[╭│├╰].*[╮│┤╯]$/, `a line out of the frame: ${l}`);
  }
}

test('/packages: the tabs, installed by you and what comes with an app, its keys without u and r', async () => {
  const {lastFrame, stdin, t, unmount} = await packagesTui();
  stdin.write('/packages\r');
  let f = await until(lastFrame, /comes with your apps/);
  assert.match(f, /Installed 2 +Available +Updates 1 +Waiting +Developer/);
  assert.match(f, /installed by you[\s\S]*control +0\.3\.0 +→ 0\.3\.1/);
  assert.match(f, /julixplot +0\.4\.1 +with Julix/);
  assert.match(f, /u update +r remove/); // control, chosen first
  assert.doesNotMatch(f, /open example|copy example/); // it has none (pb#687)
  // what it brings the apps: app packages, under the app with the owner's names (a kind not in his list keeps its words)
  assert.match(f, /App packages/);
  assert.match(f, /\[S\] toolkits {2,}control {2,}0\.3\.0/);
  assert.doesNotMatch(f, /Add-ons|It adds|Toolkit ·/);
  stdin.write('\x1b[B'); // ↓ julixplot
  f = await until(lastFrame, /Julix brings it/);
  assert.match(f, /u, r: not for a package that comes with an app/);
  assert.match(f, /Pinned by +Julix 0\.9\.2 · julixplot = 0\.4\.1/);
  // "Targets" never runs into the name (pb#325)
  assert.match(f, /\[J\] Julia packages {2,}JulixPlot {2,}0\.4\.1/);
  stdin.write('r');
  assert.match(await until(lastFrame, /✗ julixplot comes with/), /✗ julixplot comes with Julix: it goes when Julix goes/);
  assert.ok(!t.calls.some(c => c.startsWith('package remove'))); // not even asked
  stdin.write('\x1b[A'); // ↑ control
  stdin.write('u');
  await until(lastFrame, /Installed/);
  assert.ok(await until(() => (t.calls.includes('package update control') ? 'y' : ''), /y/));
  stdin.write('\x1b'); // back to the prompt
  assert.match(await until(lastFrame, /› /), /› /);
  unmount();
});

test("/packages Developer: a runtime that wasn't checked is said where the problems are, so not all is well", async () => {
  const {lastFrame, stdin, unmount} = await packagesTui(false, {
    problems: [],
    fixed: [],
    notes: [
      {what: 'julix 0.5.0 is there', fix: 'paperboat app update julix'}, // news: not a thing that wasn't looked at
      {
        what: "Julia's packages weren't checked: it didn't answer in 1 min",
        fix: 'run paperboat package doctor again once it answers',
        unchecked: 'Julia',
      },
    ],
  });
  stdin.write('/packages\r');
  await until(lastFrame, /installed by you/);
  stdin.write('\x1b[Z'); // Shift Tab, from the first tab to the last: Developer
  const f = await until(lastFrame, /weren't checked/);
  // the panel is narrow: the note is wrapped, never cut, so why is there to be read
  const panel = f.replace(/│[^\n│]*│/g, ' ').replace(/[│\s]+/g, ' ');
  assert.match(panel, /Julia's packages weren't checked: it didn't answer in 1 min/);
  assert.match(panel, /run paperboat package doctor again once it answers/);
  assert.doesNotMatch(f, /everything recorded is where it should be|julix 0\.5\.0 is there/);
  framed(f);
  unmount();
});

test('/packages: Available searched, an install refused on the line above the keys, d for details', async () => {
  const {lastFrame, stdin, unmount} = await packagesTui();
  stdin.write('/packages\r');
  await until(lastFrame, /installed by you/);
  stdin.write('/');
  for (const ch of 'lqr') stdin.write(ch);
  let f = await until(lastFrame, /\/ lqr/);
  // its description has it, before control, whose add-on provides it
  assert.match(f, /robotics-lab +0\.5\.0\s+│[\s\S]*control +0\.3\.1 +installed/);
  stdin.write('\x1b[3~'); // Delete: nothing after the cursor; Backspace takes the last letter (pb#687)
  stdin.write('x');
  await until(lastFrame, /\/ lqrx/);
  stdin.write('\x7f');
  await until(lastFrame, /\/ lqr(?!x)/);
  stdin.write('\r'); // done searching: the keys act on the chosen row
  f = await until(lastFrame, /i install +o install and open example/);
  assert.match(f, /Examples +not installed yet/);
  assert.match(f, /App packages/); // an index's package, not installed yet: the same heading
  stdin.write('i');
  f = await until(lastFrame, /✗ RigidBodyDynamics needs/);
  assert.match(f, /✗ RigidBodyDynamics needs StaticArrays 2; you have 1\.9 \(from control\) · nothing.* d details│/); // the resolver's words
  assert.doesNotMatch(f, /every folder|was not installed|checking/);
  stdin.write('d'); // in full, wrapped inside the frame (pb#324)
  f = await until(lastFrame, /robotics-lab 0\.5\.0 was not installed/);
  assert.match(f, /│ ✗ checking RigidBodyDynamics against your packages \(julia\)… +│/);
  assert.match(f, /RigidBodyDynamics needs StaticArrays 2; you have 1\.9 \(from control\) +│/);
  framed(f);
  stdin.write('?'); // the keys, in the view
  f = await until(lastFrame, /\? to close/);
  assert.match(f, /i +install the chosen package/);
  stdin.write('?');
  await until(lastFrame, /Examples/);
  stdin.write('/');
  for (const ch of 'zz') stdin.write(ch);
  assert.match(await until(lastFrame, /No package has/), /│ No package has "lqrzz"\./); // indented as the rows are (pb#325)
  unmount();
});

test("at the prompt: a package change from anywhere else is one transcript line; the TUI's own isn't repeated", async () => {
  const {lastFrame, t, unmount} = await packagesTui(true);
  await tick();
  t.emit({
    event: 'packages.changed',
    kinds: ['toolkit'],
    added: [{kind: 'toolkit', name: 'control', version: '0.3.1', owners: ['control']}],
    removed: [],
    packages: [{name: 'control', version: '0.3.1', was: '0.3.0'}],
    from: 'launcher',
  });
  t.emit({
    event: 'packages.changed',
    kinds: ['toolkit'],
    added: [],
    removed: [],
    packages: [{name: 'mine', version: '1.0.0', was: ''}],
    from: 'tui:1',
  });
  t.emit({
    event: 'packages.failed',
    package: 'robotics-lab',
    command: 'package install',
    from: 'terminal',
    why:
      "robotics-lab 0.5.0 was not installed: RigidBodyDynamics can't be installed: it conflicts with your packages, or can't be resolved; nothing was changed:\n" +
      'RigidBodyDynamics needs StaticArrays 2; you have 1.9 (from control)',
  });
  const f = await until(lastFrame, /can't be installed/);
  assert.match(f, /✓ control 0\.3\.1 installed · 1 app package · from the Launcher/);
  assert.match(f, /✗ robotics-lab can't be installed · RigidBodyDynamics needs StaticArrays 2; you have 1\.9 \(from co/); // the resolver's words, cut to the width
  assert.doesNotMatch(f, /mine 1\.0\.0/);
  unmount();
});

test('paperboatd started after the TUI (by /app open, another terminal): followed from the next command on', async () => {
  const {lastFrame, stdin, t, runs, unmount} = await packagesTui(false);
  assert.equal(t.streams(), 0); // not running at the start: never started for this
  runs.up = true; // now it runs
  stdin.write('/packages\r');
  await until(lastFrame, /installed by you/);
  stdin.write('u'); // a command: after it, the TUI asks whether paperboatd runs
  assert.ok(await until(() => (t.streams() === 1 ? 'y' : ''), /y/));
  stdin.write('\x1b'); // back to the prompt
  await until(lastFrame, /› /);
  t.emit({
    event: 'packages.changed',
    kinds: ['toolkit'],
    added: [{kind: 'toolkit', name: 'mpc', version: '0.1.2', owners: ['mpc']}],
    removed: [],
    packages: [{name: 'mpc', version: '0.1.2', was: ''}],
    from: 'julix',
  });
  assert.match(await until(lastFrame, /mpc 0\.1\.2 installed/), /✓ mpc 0\.1\.2 installed · 1 app package · from julix/);
  unmount();
});

test('the keys are written as the registry writes them, Ctrl R and Shift Tab, never with a plus (pb#625 K1)', async () => {
  const {lastFrame, stdin, unmount} = await tui();
  stdin.write('?');
  const f = await until(lastFrame, /Ctrl R +search the history/);
  assert.match(f, /Ctrl R +search the history/);
  assert.match(f, /Ctrl A E U K W +start, end/);
  assert.doesNotMatch(f, /(Ctrl|Shift|Alt)\+/);
  unmount();
  assert.match(PACKAGES_KEYS.map(([k]) => k).join('\n'), /Tab {2}Shift Tab/);
  assert.doesNotMatch(PACKAGES_KEYS.map(([k]) => k).join('\n'), /\+/);
});
