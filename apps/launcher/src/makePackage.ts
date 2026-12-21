import {quoteWord as q} from '@paperboat/client/browser';

type MakeRequest = {name: string; files: string[]; dry?: boolean; to?: string; license?: string};
type MakeDry = {files: {file: string}[]};
type MakePackageDry = {installed?: {hub?: string | null} | null};

const absolute = (path: string) => path.startsWith('/') || /^[A-Za-z]:[\\/]/.test(path) || path.startsWith('\\\\');

/** The kit names files relative to root; Paperboat's CLI takes paths on this computer. */
const under = (root: string, path: string) => {
  if (absolute(path) || !root) return path;
  const separator = root.includes('\\') && !root.includes('/') ? '\\' : '/';
  const parent = root.replace(/[\\/]+$/, '');
  return `${parent}${separator}${path.replace(/^[\\/]+/, '')}`;
};

/** The files a Launcher source contributes; packages already in a hub are not source files again. */
export function sourcePaths(dry: MakeDry, root: string, isHub: boolean): string[] {
  const separator = root.includes('\\') && !root.includes('/') ? '\\' : '/';
  const packages = `${root.replace(/[\\/]+$/, '')}${separator}packages${separator}`;
  return dry.files.filter(file => !isHub || !file.file.startsWith(packages)).map(file => file.file);
}

/** A package from this same hub is the selected source's own entry, not a competing package name. */
export function ignorePackageFromSelectedHub<T extends MakePackageDry>(dry: T, hub?: string): T {
  return hub && dry.installed?.hub === hub ? {...dry, installed: null} : dry;
}

/** Keep the CLI operation on the selected source and output: the renderer never writes package files itself. */
export function makeCommand(request: MakeRequest, root: string, hub?: string): string {
  const args = ['package make', q(request.name), ...request.files.map(file => q(under(root, file)))];
  if (request.dry) args.push('--dry-run');
  if (request.to) args.push('--to', q(request.to));
  else if (hub) args.push('--hub', q(hub));
  if (request.license) args.push('--license', q(request.license));
  return args.join(' ');
}
