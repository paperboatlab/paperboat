// The Launcher looks for programs where paperboatd and the CLI do (QA of 0.6.0, NB5): from the Finder, launchd's PATH
// has no /opt/homebrew/bin or /usr/local/bin, where node is.
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {withToolDirs} from '../electron/toolDirs.ts';

test('on macOS, launchd PATH gets Homebrew and /usr/local/bin after it, once', () => {
  assert.equal(
    withToolDirs('/usr/bin:/bin:/usr/sbin:/sbin', 'darwin'),
    '/usr/bin:/bin:/usr/sbin:/sbin:/opt/homebrew/bin:/usr/local/bin:/opt/podman/bin:/Applications/Docker.app/Contents/Resources/bin',
  );
  assert.equal(
    withToolDirs('/opt/homebrew/bin:/usr/bin', 'darwin')
      ?.split(':')
      .filter(d => d === '/opt/homebrew/bin').length,
    1,
  );
  assert.match(withToolDirs(undefined, 'darwin') ?? '', /^\/usr\/bin:\/bin:\/usr\/sbin:\/sbin:\/opt\/homebrew\/bin/);
});

test('elsewhere PATH is kept as it is', () => {
  assert.equal(withToolDirs('/usr/bin:/bin', 'linux'), '/usr/bin:/bin');
  assert.equal(withToolDirs(undefined, 'linux'), undefined);
});
