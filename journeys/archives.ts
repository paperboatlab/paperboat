// An app's release archives (pb#415): <app>-<version>.tar.gz is Linux x86_64's, and so is
// <app>-<version>-linux-x86_64.tar.gz; <app>-<version>-<os>-<arch>.tar.gz (darwin-arm64, …) is another machine's,
// which the journeys (on Linux x86_64) never install, nor any archive whose name ends in -app.tar.gz: that is the app's
// package for the package index (Malachite's, from 0.16.0). fetch.sh picks the same names.

/** The app and version of a Linux x86_64 archive's name; undefined for another machine's archive or any other file. */
export function linuxArchive(name: string): {app: string; version: string} | undefined {
  const m = /^([a-z]+)-(\d[^/]*?)(-(?:linux|darwin|windows)-[a-z0-9_]+)?\.tar\.gz$/.exec(name);
  if (!m || (m[3] && m[3] !== '-linux-x86_64') || name.endsWith('-app.tar.gz')) return undefined;
  return {app: m[1], version: m[2]};
}
