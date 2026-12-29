// The Launcher's packages (pb#9): `npm run package -w @paperboat/launcher` → release/: rpm and deb x86_64 on
// Linux, a dmg for Apple silicon on macOS. The desktop entry is linux/paperboat-launcher.desktop (electron-builder writes
// Exec itself: /opt/paperboat-launcher/paperboat-launcher, linked as /usr/bin/paperboat-launcher), the icon
// the kit's sized Paperboat tiles (the build copies them to dist/renderer/marks). Everything runs from the bundled
// dist/, so the package carries no node_modules.
const fs = require('node:fs');
const path = require('node:path');

// rpm and deb: the release after the version, as the CLI's packages (cmake: 1, or a beta's 0.beta.1, which sorts
// before its final's 1, as the betas shipped before it, 0.2.0~beta.N-1, do); the dmg's version is the whole one
// (0.2.0-beta.1). They need the CLI of their own version and release.
const release = process.env.PAPERBOAT_RELEASE || '1';
const cli = `${require('./package.json').version}-${release}`;

const {Exec, Comment, ...entry} = Object.fromEntries(
  fs
    .readFileSync(path.join(__dirname, 'linux/paperboat-launcher.desktop'), 'utf8')
    .split('\n')
    .filter(l => /^[A-Za-z]+=/.test(l))
    .map(l => [l.slice(0, l.indexOf('=')), l.slice(l.indexOf('=') + 1)]),
);

// a .pbr's type for the desktop, which the entry's MimeType opens in the Launcher (pb#535): %post reads it in
const fileType = `${path.join(__dirname, 'linux/paperboat.xml')}=/usr/share/mime/packages/paperboat-launcher.xml`;

module.exports = {
  appId: 'dev.paperboatlab.launcher',
  // the folder in /opt: no space, or Chromium's setuid sandbox (no user namespaces) can't start its zygote
  // ("failed to execvp: /opt/Paperboat"). The name people see is the desktop entry's and app.setName's.
  productName: 'paperboat-launcher',
  electronVersion: require('electron/package.json').version, // the installed one (package.json has a range)
  copyright: 'Copyright © Paperboat Lab (GPL-3.0-only)',
  directories: {output: 'release'},
  files: ['dist/**/*', '!**/*.map', '!**/icon.icns', 'package.json'],
  extraResources: [{from: '../../LICENSE', to: 'LICENSE'}],
  // Electron's fuses (#205): the packaged program is the Launcher, whatever its caller's environment says: never Node
  // (ELECTRON_RUN_AS_NODE), no NODE_OPTIONS, and no app folder beside app.asar takes its place. --inspect stays on:
  // the release journeys, paperboat's and each app's, drive the packaged Launcher through it (journeys/lib.ts).
  electronFuses: {runAsNode: false, enableNodeOptionsEnvironmentVariable: false, onlyLoadAppFromAsar: true},
  linux: {
    target: [
      {target: 'rpm', arch: 'x64'},
      {target: 'deb', arch: 'x64'},
    ],
    executableName: 'paperboat-launcher',
    syncDesktopName: true,
    category: entry.Categories.replace(/;$/, ''),
    description: Comment,
    desktop: {entry},
    icon: 'dist/renderer/marks/paperboat/desktop',
    maintainer: 'Paperboat Lab',
    artifactName: `paperboat-launcher-\${version}-${release}.\${arch}.\${ext}`,
  },
  mac: {
    target: [{target: 'dmg', arch: 'arm64'}],
    category: 'public.app-category.developer-tools',
    minimumSystemVersion: '14.0', // the CLI's CMAKE_OSX_DEPLOYMENT_TARGET (macos-packages.yml): the Launcher can't run without it (pb#641)
    icon: 'dist/renderer/marks/paperboat/icon.icns',
    identity: '-',
    hardenedRuntime: false, // ad hoc: Apple silicon runs signed code only; no Developer ID yet
    // an invitation's link opens here (electron/joinLink.ts); Linux's entry says it in its MimeType
    protocols: [{name: 'Paperboat invitation', schemes: ['paperboat']}],
    artifactName: 'paperboat-launcher-${version}-${arch}.${ext}',
  },
  // electron-builder's own list (Electron's libraries), and the CLI the Launcher runs (PAPERBOAT_BIN overrides)
  rpm: {
    packageName: 'paperboat-launcher',
    vendor: 'Paperboat Lab',
    depends: [
      'gtk3',
      'libnotify',
      'nss',
      'libXScrnSaver',
      '(libXtst or libXtst6)',
      'xdg-utils',
      'at-spi2-core',
      '(libuuid or libuuid1)',
      '(mesa-libgbm or libgbm1)', // Electron's GBM and ALSA: a minimal install (no weak deps) has neither (QA of 0.6.0, NC1)
      '(alsa-lib or libasound2)',
      `paperboat-cli = ${cli}`,
    ],
    // the /usr/bin link again once an update's old %postun has removed it (linux/posttrans.sh)
    fpm: ['--rpm-posttrans', path.join(__dirname, 'linux/posttrans.sh'), '--iteration', release, fileType],
  },
  deb: {
    packageName: 'paperboat-launcher',
    vendor: 'Paperboat Lab',
    depends: [
      'libgtk-3-0',
      'libnotify4',
      'libnss3',
      'libxss1',
      'libxtst6',
      'xdg-utils',
      'libatspi2.0-0',
      'libuuid1',
      'libgbm1',
      'libsecret-1-0',
      'libasound2t64 | libasound2',
      `paperboat-cli (= ${cli})`,
    ],
    fpm: ['--iteration', release, fileType],
    artifactName: `paperboat-launcher_\${version}-${release}_\${arch}.\${ext}`,
  },
};
