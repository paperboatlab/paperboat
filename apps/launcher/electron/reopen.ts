// The command an app hands over with `job` on launcher.sock (src/cli/main.cpp hand_to_launcher): an app's or a
// package's install or update with --reopen, and nothing else is run for the asking.

/** Its words, or null where `args` isn't such a command. */
export function reopenWords(args: unknown): string[] | null {
  if (!Array.isArray(args) || !args.every(a => typeof a === 'string' && !a.includes('\0'))) return null;
  const [group, verb] = args as string[];
  const takes = (group === 'app' && (verb === 'install' || verb === 'update')) || (group === 'package' && verb === 'install');
  return takes && args.includes('--reopen') ? (args as string[]) : null;
}
