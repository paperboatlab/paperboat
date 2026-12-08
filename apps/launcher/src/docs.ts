// The Launcher's help ids and its way into the docs (paperboat-ui docs/export.md): every page, dialog and the rail has
// a stable id; F1 with the focus in one opens its page in the docs' Interface reference, else the manual (as before),
// and a toast's Learn more its message's entry in Messages, both at the docs of the version running (`next` for a
// build that isn't a release: __DOCS__, scripts/build.ts). `npm run docs:export` writes INTERFACE and the catalogue
// (messages.ts) to docs/export/launcher/help-ids.json.
import {helpAtFocus, helpUrl, messageToast, type DocsAt, type ToastNews} from '@paperboatlab/ui';
import type {HelpEntry} from '@paperboatlab/ui/export';
import {messageSpec, type MessageId, type Said, type Values} from './messages.ts';

declare const __DOCS__: string;   // scripts/build.ts: a release's version, else "next"

/** The Launcher's name in the docs' URLs. */
export const APP = 'launcher';

/** The rail, the pages in its order, then the dialogs. `HELP.<name>` is what the page uses. */
export const INTERFACE = [
  {id: 'launcher.panel.rail', kind: 'panel', title: 'The rail'},
  {id: 'launcher.page.apps', kind: 'page', title: 'Apps'},
  {id: 'launcher.page.stations', kind: 'page', title: 'Stations'},
  {id: 'launcher.page.packages', kind: 'page', title: 'Packages'},
  {id: 'launcher.page.runtimes', kind: 'page', title: 'Runtimes'},
  {id: 'launcher.page.hubs', kind: 'page', title: 'Hubs'},
  {id: 'launcher.page.console', kind: 'page', title: 'Console'},
  {id: 'launcher.dialog.search', kind: 'dialog', title: 'Commands (Ctrl K)'},
  {id: 'launcher.dialog.settings', kind: 'dialog', title: 'Settings'},
  {id: 'launcher.dialog.about', kind: 'dialog', title: 'About Paperboat'},
  {id: 'launcher.dialog.details', kind: 'dialog', title: "A refusal's details"},
  {id: 'launcher.dialog.logs', kind: 'dialog', title: "An app's logs"},
  {id: 'launcher.dialog.restart', kind: 'dialog', title: 'Restart for an update'},
  {id: 'launcher.dialog.install-from', kind: 'dialog', title: 'Install from Git or disk'},
  {id: 'launcher.dialog.make-package', kind: 'dialog', title: 'Make a package'},
  {id: 'launcher.dialog.new-station', kind: 'dialog', title: 'New station'},
  {id: 'launcher.dialog.uninstall-station', kind: 'dialog', title: 'Uninstall a station'},
  {id: 'launcher.dialog.new-hub', kind: 'dialog', title: 'New hub'},
  {id: 'launcher.dialog.rename-hub', kind: 'dialog', title: 'Rename a hub'},
  {id: 'launcher.dialog.remove-hub', kind: 'dialog', title: 'Take a hub off the list'},
  {id: 'launcher.dialog.restore-version', kind: 'dialog', title: "Restore a hub's version"},
] as const satisfies readonly HelpEntry[];

type Name<T extends string> = T extends `launcher.${string}.${infer N}` ? N : never;
/** The ids by their last part: `HELP.apps` is "launcher.page.apps". */
export const HELP = Object.fromEntries(INTERFACE.map(e => [e.id.split('.')[2], e.id])) as {[E in (typeof INTERFACE)[number] as Name<E['id']>]: E['id']};

/** The version of the docs this Launcher opens: a release's own, else "next". */
export const DOCS_VERSION = typeof __DOCS__ === 'string' && __DOCS__ ? __DOCS__ : 'next';

/** The Launcher's docs, at this version: what F1, Learn more and the kit's DocsScope open. */
export const docsAt = (): DocsAt => ({app: APP, version: DOCS_VERSION});

/** The docs' page for a help id, at this version's docs. */
export const docsUrl = (id: string) => helpUrl(APP, DOCS_VERSION, id);

/** F1 (a keydown listener's part): the docs' page of the page or dialog with the focus (the kit's helpAtFocus);
 *  with nothing that has one, `manual`: the manual on the site, as F1 always opened. */
export const f1 = (manual: () => void) => helpAtFocus(docsAt(), manual);

/** What F1 does, for its entry in Settings › Shortcuts and keys.json. */
export const F1_DOES = 'On a page or dialog: its page in the Interface reference. Elsewhere: the manual, for this version';

/** A catalogue message as a toast, its words filled in and Learn more on its page. */
export const toast = (id: MessageId, params: Values = {}): ToastNews => messageToast(messageSpec(id)!, params, docsAt());

/** A message said elsewhere (its words filled in), as a toast with Learn more. */
export const news = (s: Said): ToastNews => ({...toast(s.id), title: s.title, ...(s.detail !== undefined ? {detail: s.detail} : {})});
