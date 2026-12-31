// What an app card's pill says while a command works on its app. The command's line (src/cli/main.cpp) is a whole
// sentence, often with a web address in it, and ran out of the card: the pill says the step in a few words, and its
// tooltip the whole line.

/** The command's own word, by its second word (`app update julix`, `package remove julix`). */
const VERBS: Record<string, string> = {
  install: 'installing',
  update: 'updating',
  uninstall: 'removing',
  remove: 'removing',
  stop: 'stopping',
  open: 'opening',
};

/** The CLI's lines that name a step, and its words. */
const STEPS: [RegExp, (m: RegExpExecArray) => string][] = [
  [/^checking .* against your packages /, () => 'checking'],
  [/^adding .* for every folder /, () => 'adding'],
  [/^removing .* from every folder /, () => 'removing'],
  [/^pulling (\S+)…$/, m => `downloading ${m[1]}`],
  [/^starting (\S+)'s machine /, m => `starting ${m[1]}`],
  [/^downloading \S+$/, () => 'downloading'],
  [/^paperboat: waiting for /, () => 'waiting'],
  // `app open` after an update that was cut short, which may not be of the app being opened
  [/^Finishing (the update of .+?|the add-ons' install)…?$/, m => `finishing ${m[1]}`],
];

export interface Step {
  label: string;
  /** every text the pill may show at this step: it keeps the widest one's room, so counting never moves it */
  labels?: string[];
}

/** `command` is the line that was run, `line` the last one it printed, if any. */
export function jobStep(command: string, line = ''): Step {
  const got = /^downloading \S+: ([\d.]+) of ([\d.]+) MB$/.exec(line);
  if (got) return {label: `downloading ${got[1]} of ${got[2]} MB`, labels: [`downloading ${got[2]} of ${got[2]} MB`]};
  for (const [known, words] of STEPS) {
    const m = known.exec(line);
    if (m) return {label: words(m)};
  }
  return {label: VERBS[command.split(' ')[1]] ?? 'working'};
}
