// npm run docs:export [-- --check]: what the docs build reads (paperboat-ui docs/export.md) for the Launcher's own UI
// (app "launcher"): its help ids (src/docs.ts and the catalogue), its keys (src/keys.ts, every page the rail can show),
// the settings it shows (the kit's schema) and its messages (src/messages.ts, then the kit's), written to
// docs/export/launcher/ (docs/export/paperboat/ is the CLI's and paperboatd's) and committed. Ctrl K's commands are
// the CLI's (commands.toml), documented with the CLI. --check (CI): fails when a file differs from what the code makes
// now, is missing or is left over, and writes nothing. The kit bundles the modules (esbuild), as the page gets them,
// and writes or checks the files.
import path from 'node:path';
import {runDocsExport} from '@paperboatlab/ui/export/files';

const root = path.join(import.meta.dirname, '..');
const entry = `
import {KIT_MESSAGES} from '@paperboatlab/ui';
import {docsExport} from '@paperboatlab/ui/export';
import {ALL_PAGES, KEYS, MENUS} from './src/keys.ts';
import {APP, INTERFACE} from './src/docs.ts';
import {MESSAGES} from './src/messages.ts';
import pkg from './package.json';
export const files = docsExport({app: APP, version: pkg.version, commands: KEYS(ALL_PAGES), menus: MENUS, ids: [...INTERFACE],
  messages: [...MESSAGES], kitMessages: KIT_MESSAGES, pages: {launcher: 'Launcher', editor: false}});  // no code editor: no Editor page
`;
process.exit(await runDocsExport({root, entry, dir: path.join(root, '../../docs/export/launcher')}));
