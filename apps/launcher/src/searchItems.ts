// Ctrl K's rows: the pages, the hubs, Settings and the manual, and every command of the registry (commands.toml and the
// installed apps' own). A command that takes something to fill in goes to the Console's line, the others run. Pure.
import type {Command as KitCommand, IconName, SearchItem} from '@paperboatlab/ui';
import type {Command} from '@paperboat/client/browser';
import {COMMAND_WORDS, OWN_WORDS} from './searchWords.ts';

export type SearchDoes = {
  page: (id: string) => void;
  hubs: () => void;
  settings: () => void;
  docs: () => void;
  about: () => void;
  run: (c: Command) => void;
  /** The Console, with the command on its line to finish. */
  fill: (c: Command) => void;
};

/** What the search starts with, by id. */
export const FIRST_STEPS = ['go:apps', 'go:hubs', 'go:packages', 'help'];

const sentence = (desc: string) => (/[.!?…]$/.test(desc) ? desc : `${desc}.`);

export const searchItems = (
  pages: {id: string; label: string; icon?: IconName; keys?: string}[],
  commands: Command[],
  shots: KitCommand[],
  does: SearchDoes,
  /** A shared hub's page in a browser: its hub and no other. */
  browser = false,
): SearchItem[] => [
  ...pages.map((p): SearchItem => {
    const own = OWN_WORDS[`go:${p.id}` as keyof typeof OWN_WORDS];
    return {
      id: `go:${p.id}`,
      label: `Go to ${p.label}`,
      ...own,
      alias: [p.label, ...own.alias], // its name typed whole: the page first, before the commands that begin with that word
      group: 'Pages',
      shortcut: p.keys,
      icon: p.icon,
      run: () => does.page(p.id),
    };
  }),
  {
    id: 'go:hubs',
    ...(browser ? {label: 'Hub', ...OWN_WORDS['go:hub']} : {label: 'Hubs (connect or manage)', ...OWN_WORDS['go:hubs']}),
    group: 'Pages',
    icon: 'hub',
    run: does.hubs,
  },
  {
    id: 'file.settings', // the kit's id for it; of two rows of one name the lesser id is first: not the command `settings`
    label: 'Settings',
    ...OWN_WORDS['file.settings'],
    group: 'Settings',
    shortcut: 'Ctrl ,',
    icon: 'a-settings',
    run: does.settings,
  },
  ...commands
    .filter(c => !c.tui)
    .map((c): SearchItem => {
      const own = COMMAND_WORDS[c.id],
        fill = /</.test(c.args);
      return {
        id: c.id,
        label: c.name,
        detail: c.args || undefined,
        description: own?.description ?? sentence(c.desc),
        alias: own?.alias,
        group: c.group,
        icon: 'command',
        action: fill ? 'fill in' : 'run',
        run: () => (fill ? does.fill(c) : does.run(c)),
      };
    }),
  ...shots.map(
    (c): SearchItem => ({
      id: c.id,
      label: c.label,
      group: 'Paperboat',
      shortcut: c.shortcut,
      icon: c.icon,
      disabled: c.enabled === false,
      why: c.why,
      run: () => c.run(),
    }),
  ),
  {id: 'help', label: 'Documentation', ...OWN_WORDS.help, group: 'Help', shortcut: 'F1', icon: 'question', action: 'open', run: does.docs},
  {id: 'about', label: 'About Paperboat', ...OWN_WORDS.about, group: 'Help', icon: 'mark-paperboat', action: 'open', run: does.about},
];
