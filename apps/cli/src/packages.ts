// /packages (pb#258): the Launcher's Packages page as a full-screen view, its tabs, list and detail, one key for each
// action. It reads the same client state (`package status`) and the indexes (`package search`); what it does is a CLI
// line run as a job, so a refusal comes back in the CLI's words and shows on the line above the keys.

import {
  fits,
  refusalReason,
  type IndexPackage,
  type PackageAddonStatus,
  type PackageStatus,
  type PackageStatusItem,
} from '@paperboat/client';
import {appPackageName} from '@paperboatlab/ui/app-packages';
import {fit, seg, table, width, type Line} from './grid.ts';
import {C} from './theme.ts';

export type PackagesTab = 'installed' | 'available' | 'updates' | 'waiting' | 'developer';
export const TABS: PackagesTab[] = ['installed', 'available', 'updates', 'waiting', 'developer'];

export interface PackagesView {
  tab: PackagesTab;
  pick: number;
  query: string;
  /** `/` was pressed: keys type into the search. */
  searching: boolean;
  /** The last refusal (the CLI's words) and whether `d` opened it in full. */
  refusal: string | null;
  details: boolean;
  /** `?`: the keys, in the detail's place, until `?` again. */
  help?: boolean;
  /** A line run from the view, while it runs. */
  working: string | null;
  index: IndexPackage[];
  /** `package doctor --json`. `unchecked`: the runtime a note says wasn't looked at. */
  doctor: {problems: {what: string; fix: string}[]; fixed: string[]; notes?: {what: string; fix: string; unchecked?: string}[]} | null;
}

export const openView = (): PackagesView => ({
  tab: 'installed',
  pick: 0,
  query: '',
  searching: false,
  refusal: null,
  details: false,
  working: null,
  index: [],
  doctor: null,
});

/** A row of the list: an installed package, or one of the indexes. */
export interface Row {
  name: string;
  version: string;
  description: string;
  status?: PackageStatusItem;
  entry?: IndexPackage;
  /** The newer version its index has. */
  update?: string;
  /** The app it comes with. */
  with?: string;
}

const newer = (a: string, b: string) => !fits(a, `<=${b}`);
const fromIndex = (p: PackageStatusItem) => (p.source.startsWith('index:') ? p.source.slice(6, p.source.indexOf(' ')) : '');

export function installedRows(s: PackageStatus | null, index: IndexPackage[]): Row[] {
  const rows = (s?.packages ?? []).map((p): Row => {
    const top = index.find(e => e.name === p.name && e.index === fromIndex(p) && !e.shadowed);
    return {
      name: p.name,
      version: p.version,
      description: p.description ?? '',
      status: p,
      entry: top,
      update: top && newer(top.version, p.version) ? top.version : undefined,
      with: p.pinned_by?.label,
    };
  });
  // installed by you, then comes with your apps
  return [...rows.filter(r => !r.with), ...rows.filter(r => r.with)];
}

export function availableRows(index: IndexPackage[], query: string): Row[] {
  const q = query.trim().toLowerCase();
  const all = index.filter(e => !e.shadowed).map((e): Row => ({name: e.name, version: e.version, description: e.description, entry: e}));
  if (!q) return all;
  const rank = (r: Row) =>
    r.name.toLowerCase().includes(q)
      ? 0
      : r.description.toLowerCase().includes(q)
        ? 1
        : (r.entry?.addons ?? []).some(a => a.name.toLowerCase().includes(q) || a.provides.some(p => p.toLowerCase().includes(q)))
          ? 2
          : -1;
  return all
    .map((r, i) => ({r, i, k: rank(r)}))
    .filter(x => x.k >= 0)
    .sort((a, b) => a.k - b.k || a.i - b.i)
    .map(x => x.r);
}

/** The rows the tab lists. */
export function rowsOf(v: PackagesView, s: PackageStatus | null): Row[] {
  const installed = installedRows(s, v.index);
  if (v.tab === 'installed') return installed;
  if (v.tab === 'updates') return installed.filter(r => r.update && !r.with);
  if (v.tab === 'available') return availableRows(v.index, v.query);
  return [];
}

export const chosen = (v: PackagesView, s: PackageStatus | null): Row | undefined => {
  const rows = rowsOf(v, s);
  return rows[Math.min(v.pick, rows.length - 1)];
};

const kindWords = (k: string) => k.replace(/-/g, ' ').replace(/^./, c => c.toUpperCase());
// where an app package goes: the app's letter and the owner's words ([S] toolkits: the terminal has no file-tree marks),
// the kit's `appPackageName`; a kind not in his list keeps its words
const goesTo = (a: PackageAddonStatus) => {
  const named = appPackageName(a.kind);
  if (named) return a.goes_to ? named : `${named} · waiting`;
  return a.goes_to ? `${kindWords(a.kind)} · ${a.goes_to.label}` : `${kindWords(a.kind)} · waiting`;
};

/** The first example the row's package has, by name. */
export const exampleOf = (r: Row | undefined) =>
  r && (r.status?.addons.find(a => a.kind === 'example')?.name ?? r.entry?.addons?.find(a => a.kind === 'example')?.name);

/** The keys line: what the chosen row takes on this tab; the example keys only where there is one (pb#687). */
export function keysOf(v: PackagesView, r: Row | undefined, installed: boolean): string {
  if (v.searching) return 'type to search  Enter done  Esc clear';
  const pkg = !r
    ? ''
    : !installed
      ? `i install  ${exampleOf(r) ? 'o install and open example  ' : ''}`
      : r.with
        ? 'u, r: not for a package that comes with an app  '
        : `${r.update ? 'u update  ' : ''}r remove  ${exampleOf(r) ? 'o open example  c copy example  ' : ''}`;
  const tab = v.tab === 'developer' ? 'f repair  ' : '';
  return `↑↓ choose  Tab next tab  / search  ${pkg}${tab}${v.refusal ? 'd details  ' : ''}? keys  Esc back to the prompt`;
}

function listLines(v: PackagesView, s: PackageStatus | null, rows: Row[], pick: number, w: number): Line[] {
  const nameW = Math.max(8, ...rows.map(r => r.name.length));
  const row = (r: Row, i: number): Line => {
    const bg = i === pick ? C.selbg : undefined;
    const end =
      v.tab === 'available'
        ? installedRows(s, []).some(x => x.name === r.name)
          ? 'installed'
          : ''
        : r.with
          ? `with ${r.with}`
          : r.update
            ? `→ ${r.update}`
            : (() => {
                const n = (s?.waiting ?? []).filter(a => a.owner === r.name || a.owners?.includes(r.name)).length;
                return n ? `${n} waiting` : '';
              })();
    return fit(
      [
        {text: v.tab === 'installed' ? '  ' : ' ', bg},
        {text: r.name.padEnd(nameW + 2), color: C.fg, bold: i === pick, bg},
        {text: r.version.padEnd(8), color: C.mu, bg},
        {text: end, color: r.update && !r.with ? C.p : C.mu, bg},
      ],
      w,
      bg,
    );
  };
  const out: Line[] = [];
  if (v.tab === 'available') out.push([seg(' / ', C.mu), seg(v.query, C.fg, true), ...(v.searching ? [{text: ' ', bg: C.fg}] : [])], []);
  if (v.tab === 'installed') {
    let group = '';
    rows.forEach((r, i) => {
      const g = r.with ? 'comes with your apps' : 'installed by you';
      if (g !== group) out.push(...(group ? [[]] : []), [seg(` ${g}`, C.mu)]), (group = g);
      out.push(row(r, i));
    });
  } else
    rows.forEach((r, i) => {
      out.push(row(r, i));
    });
  if (!rows.length && v.tab !== 'waiting' && v.tab !== 'developer')
    out.push([
      seg(
        ' ' +
          (v.tab === 'installed'
            ? 'No packages yet: Available lists what the indexes have.'
            : v.tab === 'updates'
              ? 'Everything is the newest its index has.'
              : v.query
                ? `No package has "${v.query}".`
                : 'The indexes have no packages.'),
        C.mu,
      ),
    ]);
  return out;
}

function detailLines(v: PackagesView, s: PackageStatus | null, r: Row | undefined, w: number): Line[] {
  if (v.tab === 'waiting') {
    const w = s?.waiting ?? [];
    return w.length
      ? [
          [seg('Waiting', C.fg, true)],
          ...w.map(a => [
            seg(`${a.name}  `, C.fg),
            seg(`${kindWords(a.kind)} · from ${a.owner || 'loose'}: waits for an app or runtime that takes ${a.kind}`, C.mu),
          ]),
        ]
      : [[seg('Nothing is waiting: every app package went where its kind goes.', C.mu)]];
  }
  if (v.tab === 'developer') {
    const d = v.doctor;
    // what couldn't be looked at stands with what is wrong, so nothing says all is well of it; wrapped, to be read whole
    const unchecked: Line[] = (d?.notes ?? [])
      .filter(n => n.unchecked)
      .flatMap(n => [
        ...wrap(n.what, w - 2, 4).map((t, i): Line => [seg(i ? '  ' : '· ', C.mu), seg(t)]),
        ...wrap(n.fix, w - 2, 4).map((t): Line => [seg('  '), seg(t, C.mu)]),
      ]);
    return [
      [seg('Doctor', C.fg, true), seg('  paperboat package doctor', C.mu)],
      ...(!d
        ? [[seg('checking…', C.mu)]]
        : d.problems.length || unchecked.length
          ? [...d.problems.map(p => [seg('✗ ', C.bad), seg(p.what), seg(p.fix ? `  ${p.fix}` : '', C.mu)]), ...unchecked]
          : [[seg('✓ ', C.fg), seg('everything recorded is where it should be', C.mu)]]),
      ...(d?.fixed.length ? d.fixed.map(f => [seg('✓ ', C.fg), seg(f, C.mu)]) : []),
      [],
      [seg('Kinds', C.fg, true)],
      ...(s?.kinds ?? []).map(k => [seg(k.kind.padEnd(20), C.fg), seg(`${k.label} · ${k.by}`, C.mu)]),
    ];
  }
  if (!r) return [];
  const p = r.status,
    e = r.entry;
  const facts = [
    r.with ? `comes with ${r.with}` : '',
    p?.license ?? e?.license ?? '',
    [p?.publisher ?? e?.publisher, e?.signed ? 'signed' : ''].filter(Boolean).join(', '),
    r.update && !r.with ? `→ ${r.update}` : '',
  ].filter(Boolean);
  const addons = p
    ? p.addons.map(a => [goesTo(a), a.name, a.version])
    : (e?.addons ?? []).map(a => [appPackageName(a.kind) ?? kindWords(a.kind), a.name, '']);
  const examples = addons.filter((_, i) => (p ? p.addons[i].kind : e?.addons?.[i].kind) === 'example');
  const out: Line[] = [
    [seg(r.name, C.fg, true), seg(` ${r.version}`, C.mu), seg(facts.length ? ` · ${facts.join(' · ')}` : '', C.mu)],
    [seg(r.description, C.mu)],
    [],
  ];
  if (r.with)
    out.push(
      [seg(`${r.with} brings it and keeps it at the version it needs.`)],
      [seg(`It updates when ${r.with} updates and goes when ${r.with} goes,`, C.mu)],
      [seg("so it can't be removed or updated on its own.", C.mu)],
      [],
    );
  // each column as wide as its widest cell, up to its cap, two spaces between (pb#325)
  out.push(
    [seg('App packages', C.fg, true)],
    ...table(
      addons.map(([g, n, ver]) => [[seg(g, C.mu)], [seg(n, C.fg)], [seg(ver, C.mu)]]),
      [40, 28, 16],
    ),
    [],
  );
  if (examples.length)
    out.push(
      [seg('Examples', C.fg, true), seg(p ? '  open read-only' : '  not installed yet: o installs and opens', C.mu)],
      ...examples.map(([, n]) => [seg(n, C.fg)]),
      [],
    );
  const deps = Object.entries(p?.dependencies ?? e?.dependencies ?? {});
  const have = (n: string) => s?.packages.find(x => x.name === n)?.version;
  if (deps.length)
    out.push([
      seg('Needs  ', C.mu),
      seg(deps.map(([n, range]) => `${n} ${range}${have(n) ? ` ✓ ${have(n)}` : ' (not installed)'}`).join(', ')),
    ]);
  if (p?.pinned_by) out.push([seg('Pinned by  ', C.mu), seg(`${p.pinned_by.label} ${p.pinned_by.version} · ${r.name} = ${r.version}`)]);
  if (p?.used_by?.length) out.push([seg('Used by    ', C.mu), seg(p.used_by.map(u => u.label).join(', '))]);
  return out;
}

/** Text as lines at most w wide: its own lines, each broken at spaces (a word longer than w is cut), at most `most`
 *  lines, the last ending in "…" when there was more (pb#324). */
export function wrap(text: string, w: number, most: number): string[] {
  const out: string[] = [];
  for (const para of text.replace(/\s+$/, '').split('\n')) {
    let line = '';
    for (const word of para.split(/ +/)) {
      const next = line ? `${line} ${word}` : word;
      if ([...next].length <= w) line = next;
      else {
        if (line) out.push(line);
        line = [...word].length > w ? [...word].slice(0, w).join('') : word;
      }
    }
    out.push(line);
  }
  if (out.length <= most) return out;
  const cut = out.slice(0, most);
  cut[most - 1] = [...cut[most - 1]].slice(0, w - 1).join('') + '…';
  return cut;
}

/** The view, w wide and h high: the tabs, the list beside the detail, a refusal and the keys. */
export function packagesLines(v: PackagesView, s: PackageStatus | null, w: number, h: number, frame = ''): Line[] {
  const installed = installedRows(s, v.index);
  const rows = rowsOf(v, s);
  const pick = Math.min(v.pick, rows.length - 1);
  const r = rows[pick];
  const count = (t: PackagesTab) =>
    t === 'installed'
      ? installed.length
      : t === 'updates'
        ? installed.filter(x => x.update && !x.with).length
        : t === 'waiting'
          ? (s?.waiting.length ?? 0)
          : 0;
  const tabs: Line = TABS.flatMap(t => {
    const n = count(t),
      label = t[0].toUpperCase() + t.slice(1);
    return [seg(t === TABS[0] ? '  ' : '   '), seg(label, t === v.tab ? C.fg : C.mu, t === v.tab), ...(n ? [seg(` ${n}`, C.mu)] : [])];
  });
  const inner = w - 2,
    left = Math.min(40, Math.floor(inner * 0.36)),
    right = inner - left - 1;
  const foot: Line[] = [];
  if (v.working) foot.push([seg(` ${frame} `, C.p), seg(v.working, C.mu)]);
  if (v.refusal) {
    // the resolver's words, cut to leave room for "d details"; d: all that the command said
    const short = `${refusalReason(v.refusal) || v.refusal.split('\n')[0]} · nothing was changed`;
    if (v.details)
      foot.push(
        ...wrap(v.refusal, inner - 3, Math.max(1, Math.floor(h / 3))).map((t, i): Line => [seg(i ? '   ' : ' ✗ ', C.bad), seg(t, C.bad)]),
      );
    else foot.push([seg(' ✗ ', C.bad), ...fit([seg(short, C.bad)], inner - 3 - 11), seg('  d details', C.mu)]);
  }
  foot.push([seg(' ' + keysOf(v, r, Boolean(r && installed.some(x => x.name === r.name))), C.mu)]);
  const bodyH = Math.max(4, h - 5 - foot.length);
  const l = listLines(v, s, rows, pick, left - 1);
  const d = v.help
    ? [
        [seg('Keys', C.fg, true), seg('  ? to close', C.mu)],
        [],
        ...PACKAGES_KEYS.map(([k, x]): Line => [seg(k.padEnd(16), C.fg, true), seg(x, C.mu)]),
      ]
    : detailLines(v, s, r, right - 1);
  // the chosen row in sight
  const at = l.findIndex(x => x.some(sg => sg.bg === C.selbg));
  const from = at >= bodyH ? at - bodyH + 1 : 0;
  const body: Line[] = Array.from({length: bodyH}, (_, i) => [
    seg('│', C.ln),
    ...fit(l[from + i] ?? [], left),
    seg('│', C.ln),
    seg(' '),
    ...fit(d[i] ?? [], right - 1),
    seg('│', C.ln),
  ]);
  const title = ' Packages ';
  return [
    [seg('╭─', C.ln), seg(title, C.fg, true), seg('─'.repeat(Math.max(0, w - 3 - width([seg(title)]))) + '╮', C.ln)],
    [seg('│', C.ln), ...fit(tabs, inner), seg('│', C.ln)],
    [seg('├' + '─'.repeat(left) + '┬' + '─'.repeat(right) + '┤', C.ln)],
    ...body,
    [seg('├' + '─'.repeat(left) + '┴' + '─'.repeat(right) + '┤', C.ln)],
    ...foot.map(f => [seg('│', C.ln), ...fit(f, inner), seg('│', C.ln)]),
    [seg('╰' + '─'.repeat(inner) + '╯', C.ln)],
  ];
}

export const PACKAGES_KEYS: [string, string][] = [
  ['↑ ↓', 'choose'],
  ['Tab  Shift Tab', 'the next tab, the one before'],
  ['/', 'search the indexes (Available)'],
  ['i', 'install the chosen package'],
  ['u', 'update it (not one that comes with an app)'],
  ['r', 'remove it (not one that comes with an app)'],
  ['o', 'open its first example; not installed: install it and open'],
  ['c', 'copy its first example to this folder'],
  ['f', 'repair (Developer: package doctor --fix)'],
  ['d', 'the last refusal in full'],
  ['Esc', 'back to the prompt'],
];
