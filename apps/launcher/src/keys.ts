// The Launcher's keys, for Settings › Shortcuts and docs/export/launcher/keys.json (it has no menu bar, so no command registry
// beyond these; a command line of the CLI's is Ctrl K's, from commands.toml). Pure, so the export reads it.
import type {Command, CommandMenu} from '@paperboatlab/ui';
import {screenshotCommands} from '@paperboatlab/ui/annotate';
import {F1_DOES} from './docs.ts';

export const MENUS: CommandMenu[] = [{id: 'launcher', label: 'Launcher'}, {id: 'pages', label: 'Pages'}];

/** The keys, with the rail's pages as they are (`keys`: Alt+1…). */
export const KEYS = (pages: {label: string; keys?: string}[]): Command[] => [
  {id: 'search', label: 'Commands', menu: 'launcher', group: 'k', shortcut: 'Ctrl K', run: () => {}},
  {id: 'settings', label: 'Settings', menu: 'launcher', group: 'k', shortcut: 'Ctrl ,', run: () => {}},
  {id: 'help', label: 'Documentation', menu: 'launcher', group: 'k', shortcut: 'F1', keyDoes: F1_DOES, run: () => {}},
  ...screenshotCommands({menu: 'launcher', group: 's', onAnnotate: () => {}, onCopy: () => {}, onRetake: () => {}}),  // the kit's: App.tsx runs them
  ...pages.map(p => ({id: `go:${p.label}`, label: p.label, menu: 'pages', group: 'p', shortcut: p.keys?.replace('+', ' '), run: () => {}})),
];

/** Every page the rail can show, in its order (Stations when an app adds them, Hubs when Malachite is there). */
export const ALL_PAGES = ['Apps', 'Stations', 'Packages', 'Runtimes', 'Hubs', 'Console'].map((label, i) => ({label, keys: `Alt+${i + 1}`}));
