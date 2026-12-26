// A .pbr on the desktop (pb#535): the type the rpm and the deb install is the one the Launcher's entry opens.
import assert from 'node:assert/strict';
import {existsSync, readFileSync} from 'node:fs';
import {createRequire} from 'node:module';
import {test} from 'node:test';

const config = createRequire(import.meta.url)('../electron-builder.cjs');

test('the packages install a type for .pbr, and the Launcher opens it', () => {
  const into = '=/usr/share/mime/packages/paperboat-launcher.xml';
  for (const kind of ['rpm', 'deb']) {
    const given = (config[kind].fpm as string[]).find(a => a.endsWith(into));
    assert.ok(given, `${kind} installs no type`);
    const file = given.slice(0, -into.length);
    assert.ok(existsSync(file), `${file} isn't there`);
    const xml = readFileSync(file, 'utf8');
    assert.match(xml, /<glob pattern="\*\.pbr"\/>/);
    assert.equal(config.linux.desktop.entry.MimeType, `${/<mime-type type="([^"]+)">/.exec(xml)?.[1]};x-scheme-handler/paperboat;`);
  }
});

// A link of an invitation (electron/joinLink.ts): the packaged Launcher is what the system hands it to.
test('the packages say that the Launcher takes paperboat: links', () => {
  assert.match(config.linux.desktop.entry.MimeType, /;x-scheme-handler\/paperboat;$/);
  assert.deepEqual(
    config.mac.protocols.flatMap((p: {schemes: string[]}) => p.schemes),
    ['paperboat'],
  );
  // at the top they would take the place of the MimeType the entry names, and the .pbr with it
  assert.equal(config.protocols, undefined);
  assert.equal(config.linux.protocols, undefined);
});
