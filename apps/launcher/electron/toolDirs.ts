// Where the programs Paperboat runs are put, after what PATH has: as paperboatd and the CLI look (paths::add_tool_dirs
// in src/lib/paths.cpp). On macOS a Launcher opened from the Finder or the Dock has launchd's PATH
// (/usr/bin:/bin:/usr/sbin:/sbin), without Homebrew's /opt/homebrew/bin or /usr/local/bin, where node and the
// paperboat pkg are; every CLI the Launcher runs gets this PATH (QA of 0.6.0, NB5). Elsewhere PATH is kept.

const macDirs = ['/opt/homebrew/bin', '/usr/local/bin', '/opt/podman/bin', '/Applications/Docker.app/Contents/Resources/bin'];

export const withToolDirs = (path: string | undefined, platform: string): string | undefined => {
  if (platform !== 'darwin') return path;
  const have = (path || '/usr/bin:/bin:/usr/sbin:/sbin').split(':');
  return [...have, ...macDirs.filter(d => !have.includes(d))].join(':');
};
