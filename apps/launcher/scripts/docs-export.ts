// npm run docs:export [-- --check]: what the docs build reads (paperboat-ui docs/export.md), for two apps of this
// repository, each in its folder of docs/export/:
// - launcher/: the Launcher's own UI (app "launcher"): its help ids (src/docs.ts and the catalogue), its keys
//   (src/keys.ts, every page the rail can show, then the kit's Screenshot and annotate, kitCommands), the settings
//   it shows (the kit's schema) and its messages (src/messages.ts, then the kit's). Ctrl K's commands are the CLI's
//   (commands.toml), documented with the CLI.
// - paperboat/: the platform (app "paperboat"): the CLI's message catalogue, src/cli/messages.toml, which the CLI
//   embeds and says by id (src/cli/said.hpp); no keys, commands or settings (no window, so kitCommands: false; the
//   CLI has no Settings; its commands are documented from commands.toml). Its version is the platform's
//   (CMakeLists.txt).
// They are committed. --check (CI): fails when a file differs from what the code makes now, is missing or is left
// over, and writes nothing. The kit bundles the modules (esbuild), as the page gets them, and writes or checks the
// files; this script lives with the Launcher because the kit does.
import fs from 'node:fs';
import path from 'node:path';
import {parse} from 'smol-toml';
import {runDocsExport} from '@paperboatlab/ui/export/files';

const root = path.join(import.meta.dirname, '..');
// toasts whose whole title is a value: the docs list each by a name of its own; the toast keeps its words
const NAMES = {
  'launcher.msg.command-running': 'Command running',
  'launcher.msg.command-done': 'Command done',
  'launcher.msg.app-reopens': 'App updated while open',
  'launcher.msg.packages-changed': 'Packages changed',
  'launcher.msg.packages-refused': 'Package change refused',
};
const entry = `
import {KIT_MESSAGES} from '@paperboatlab/ui';
import {docsExport} from '@paperboatlab/ui/export';
import {ALL_PAGES, KEYS, MENUS} from './src/keys.ts';
import {APP, INTERFACE} from './src/docs.ts';
import {MESSAGES} from './src/messages.ts';
import pkg from './package.json';
const names = ${JSON.stringify(NAMES)};
export const files = docsExport({app: APP, version: pkg.version, commands: KEYS(ALL_PAGES), menus: MENUS, ids: [...INTERFACE],
  messages: MESSAGES.map(m => ({...m, title: names[m.id] ?? m.title})), kitMessages: KIT_MESSAGES, kitCommands: {menu: 'launcher', group: 's'},  // in the Launcher menu, as App.tsx has it
  pages: {launcher: 'Launcher', editor: false}});  // no code editor: no Editor page
`;

// the platform's: the CLI's catalogue, each message an error it sends (`from: "server"`), at the platform's version
const repo = path.join(root, '../..');
type Entry = {id: string; level?: string; title: string; params?: Record<string, string>; meaning: string; fix: string};
const toml = parse(fs.readFileSync(path.join(repo, 'src/cli/messages.toml'), 'utf8')) as {message: Entry[]};
const messages = toml.message.map(({id, level, title, params, meaning, fix}) => ({
  id,
  level: level ?? 'error',
  from: 'server',
  title,
  ...(params ? {params} : {}),
  meaning,
  fix,
}));
const version = fs.readFileSync(path.join(repo, 'CMakeLists.txt'), 'utf8').match(/project\(paperboat VERSION ([\d.]+)/)![1];
const platform = `
import {docsExport} from '@paperboatlab/ui/export';
export const files = docsExport({app: 'paperboat', version: ${JSON.stringify(version)}, commands: [], menus: [], ids: [], pages: {general: false, editor: false},
  kitCommands: false, messages: ${JSON.stringify(messages)}});
`;
const launcher = await runDocsExport({root, entry, dir: path.join(repo, 'docs/export/launcher')});
process.exit(launcher || (await runDocsExport({root, entry: platform, dir: path.join(repo, 'docs/export/paperboat')})));
