// The Launcher's help ids and its way into the docs (paperboat-ui docs/export.md): every page, dialog and the rail has
// a stable id; F1 with the focus in one opens its page in the docs' Interface reference, else the manual (as before),
// and a toast's Learn more its message's entry in Messages, both at the docs of the version running (`next` for a
// build that isn't a release: __DOCS__, scripts/build.ts). `npm run docs:export` writes INTERFACE and the catalogue
// (messages.ts) to docs/export/launcher/help-ids.json.
import {HELP_DOCS, appDocs, guideItems, helpIdAt, helpUrl, type GuidePage} from '@paperboatlab/ui';
import type {HelpEntry} from '@paperboatlab/ui/export';
import {MESSAGES, type MessageId} from './messages.ts';

declare const __DOCS__: string; // scripts/build.ts: a release's version, else "next"
declare const __GUIDE__: GuidePage[]; // and the pages of Paperboat's two manuals

/** The Launcher's name in the docs' URLs. */
export const APP = 'launcher';

/** The rail, the pages in its order, then the dialogs. `HELP.<name>` is what the page uses. */
export const INTERFACE = [
  {id: 'launcher.panel.rail', kind: 'panel', title: 'The rail'},
  {id: 'launcher.page.apps', kind: 'page', title: 'Apps'},
  {id: 'launcher.page.stations', kind: 'page', title: 'Stations'},
  {id: 'launcher.page.packages', kind: 'page', title: 'Packages'},
  {id: 'launcher.page.runtimes', kind: 'page', title: 'Runtimes'},
  {id: 'launcher.page.console', kind: 'page', title: 'Console'},
  {id: 'launcher.dialog.hubs', kind: 'dialog', title: 'Hubs'},
  {id: 'launcher.dialog.connect-remote', kind: 'dialog', title: 'Connect to remote hub'},
  {id: 'launcher.dialog.search', kind: 'dialog', title: 'Commands (Ctrl K)'},
  {id: 'launcher.dialog.settings', kind: 'dialog', title: 'Settings'},
  {id: 'launcher.dialog.about', kind: 'dialog', title: 'About Paperboat'},
  {id: 'launcher.dialog.logs', kind: 'dialog', title: "An app's logs"},
  {id: 'launcher.dialog.restart', kind: 'dialog', title: 'Restart for an update'},
  {id: 'launcher.dialog.install-from', kind: 'dialog', title: 'Install from Git or disk'},
  {id: 'launcher.dialog.make-package', kind: 'dialog', title: 'Make a package'},
  {id: 'launcher.dialog.rename-station', kind: 'dialog', title: 'Rename station'},
  {id: 'launcher.dialog.uninstall-station', kind: 'dialog', title: 'Uninstall a station'},
  {id: 'launcher.dialog.new-hub', kind: 'dialog', title: 'New hub'},
  {id: 'launcher.dialog.rename-hub', kind: 'dialog', title: 'Rename a hub'},
  {id: 'launcher.dialog.remove-hub', kind: 'dialog', title: 'Take a hub off the list'},
  {id: 'launcher.dialog.restore-version', kind: 'dialog', title: "Restore a hub's version"},
  {id: 'launcher.dialog.unsaved', kind: 'dialog', title: 'Save changes?'},
] as const satisfies readonly HelpEntry[];

const docs = appDocs({app: APP, version: typeof __DOCS__ === 'string' ? __DOCS__ : undefined, ids: INTERFACE, messages: MESSAGES});

/** The ids by name (`HELP.apps`), the Launcher's docs at this version (a release's own, else "next": __DOCS__,
 *  scripts/build.ts) and a catalogue message as a toast with Learn more (`toast`; `news` for one said elsewhere): the
 *  kit's appDocs. */
export const {HELP, docsAt, docsUrl, toast, news, failed} = docs;

// The kit opens its docs in a window over the work, from an export in the app's own package. The Launcher has none yet:
// until it does, F1 and Ctrl K's pages of the guide open the docs site in the browser.
const inBrowser = (url: string) => void window.open(url, '_blank', 'noopener');

/** F1: the docs' page of the page or dialog with the focus; with nothing that has one, `manual`. */
export const f1 = (manual: () => void) => {
  const id = helpIdAt(document.activeElement);
  if (id) inBrowser(docsUrl(id));
  else manual();
};

/** What F1 does, for its entry in Settings › Shortcuts and keys.json. */
export const F1_DOES = 'On a page or dialog: its page in the Interface reference. Elsewhere: the manual, for this version';

/** The platform's name in the docs' URLs: the manuals, and the CLI's and paperboatd's messages (src/cli/messages.toml). */
export const PLATFORM = 'paperboat';

/** Ctrl K's rows for the manuals' pages. */
export const GUIDE_ITEMS = guideItems(typeof __GUIDE__ === 'object' ? __GUIDE__ : [], page =>
  inBrowser(`${HELP_DOCS}${PLATFORM}/${docsAt().version}/${page.split('/').map(encodeURIComponent).join('/')}.html`),
);

/** A failed command's Learn more: the CLI says its refusal's id as `msg` (src/cli/said.hpp), whose page is in the
 *  platform's docs, at this version (the Launcher and the CLI are released together); a refusal without one keeps the
 *  toast's own. */
export const cliHelp = (job: {extra?: Record<string, unknown>}): {help?: string} => {
  const msg = job.extra?.msg;
  return typeof msg === 'string' && /^paperboat\.msg\.[a-z0-9-]+$/.test(msg) ? {help: helpUrl(PLATFORM, docsAt().version, msg)} : {};
};

/** What a failed command said, as a toast of the Launcher's catalogue by the kit's `failed`: its first line as `{error}`,
 *  Details for all of it when there is more, and Learn more on the CLI's own message when the job names one. */
export const jobFailed = (id: MessageId, job: {error?: string; extra?: Record<string, unknown>}, params?: Parameters<typeof toast>[1]) =>
  failed(id, {message: job.error || 'failed', ...cliHelp(job)}, params);
