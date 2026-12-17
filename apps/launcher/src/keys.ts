// The Launcher's keys, for Settings › Shortcuts and docs/export/launcher/keys.json (it has no menu bar, so no command registry
// beyond these; a command line of the CLI's is Ctrl K's, from commands.toml). Pure, so the export reads it.
import type {Chord, Command, CommandMenu} from '@paperboatlab/ui';
import {F1_DOES} from './docs.ts';

export const MENUS: CommandMenu[] = [
  {id: 'launcher', label: 'Launcher'},
  {id: 'pages', label: 'Pages'},
];

/** The keys, with the rail's pages as they are (`keys`: Alt+1…). The kit's Screenshot and annotate commands (no keys)
 *  aren't here: App.tsx adds them from useScreenshot, and docsExport from kitCommands. */
export const KEYS = (pages: {label: string; keys?: string}[]): Command[] => [
  {id: 'search', label: 'Commands', menu: 'launcher', group: 'k', shortcut: 'Ctrl K', run: () => {}},
  {id: 'settings', label: 'Settings', menu: 'launcher', group: 'k', shortcut: 'Ctrl ,', run: () => {}},
  {id: 'help', label: 'Documentation', menu: 'launcher', group: 'k', shortcut: 'F1', keyDoes: F1_DOES, run: () => {}},
  ...pages.map(p => ({id: `go:${p.label}`, label: p.label, menu: 'pages', group: 'p', shortcut: p.keys?.replace('+', ' '), run: () => {}})),
];

/** Ctrl K (Commands) and Ctrl , (Settings), as App.tsx hears them through the kit's chordMatches: ⌘ on a Mac, where
 *  Control K is the text fields' own (paperboat-ui#243). */
export const SEARCH_KEY: Chord = {key: 'k', ctrl: true};
export const SETTINGS_KEY: Chord = {key: ',', ctrl: true};

/** Every page the rail can show, in its order (Stations when an app adds them, Hubs when Malachite is there). */
export const ALL_PAGES = ['Apps', 'Stations', 'Packages', 'Runtimes', 'Hubs', 'Console'].map((label, i) => ({label, keys: `Alt+${i + 1}`}));
