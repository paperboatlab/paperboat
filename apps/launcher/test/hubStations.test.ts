import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {
  existsSync,
  lstatSync,
  mkdirSync,
  mkdtempSync,
  readFileSync,
  realpathSync,
  rmSync,
  statSync,
  symlinkSync,
  writeFileSync,
} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {FolderTrash} from '@paperboatlab/ui/trash-server';
import {renameHubStation, trashHubStation} from '../electron/hubStations.ts';

function makeHub(t: TestContext) {
  const base = realpathSync(mkdtempSync(join(tmpdir(), 'pb-stations-')));
  t.after(() => rmSync(base, {recursive: true, force: true}));
  const hub = join(base, 'lab');
  mkdirSync(join(hub, '.paperboat'), {recursive: true});
  mkdirSync(join(hub, 'stations'));
  writeFileSync(join(hub, '.paperboat', 'hub.toml'), 'id = "h1"\nname = "Furuta Lab"\n');
  writeFileSync(join(hub, 'stations', 'valve.pst'), 'valve');
  writeFileSync(join(hub, 'pump.pst'), 'pump');
  return {base, hub};
}

test("a deleted station goes to the hub's trash, and comes back from there", t => {
  const {hub} = makeHub(t);
  trashHubStation(hub, 'stations/valve.pst');
  assert.equal(existsSync(join(hub, 'stations', 'valve.pst')), false);
  const trash = new FolderTrash({root: hub, dir: join(hub, '.paperboat', 'trash')});
  const [entry] = trash.list();
  assert.deepEqual([entry.path, entry.kind, entry.actor], ['stations/valve.pst', 'file', 'Paperboat']);
  trash.restore(entry.id);
  assert.equal(readFileSync(join(hub, 'stations', 'valve.pst'), 'utf8'), 'valve');
});

test('a station is renamed by a move, never over something that is there', t => {
  const {base, hub} = makeHub(t);
  const before = statSync(join(hub, 'stations', 'valve.pst'));
  const renamed = renameHubStation(hub, 'stations/valve.pst', 'more/v2.pst');
  assert.deepEqual([renamed.name, renamed.relPath, renamed.size], ['v2', 'more/v2.pst', 5]);
  assert.equal(statSync(join(hub, 'more', 'v2.pst')).ino, before.ino); // the file itself, no copy of it
  assert.equal(existsSync(join(hub, 'stations', 'valve.pst')), false);

  assert.throws(() => renameHubStation(hub, 'more/v2.pst', 'pump.pst'), /is there now/);
  // a link to nowhere: written through, the station would land outside the hub
  symlinkSync(join(base, 'outside.pst'), join(hub, 'link.pst'));
  assert.throws(() => renameHubStation(hub, 'more/v2.pst', 'link.pst'), /is there now/);
  assert.equal(existsSync(join(base, 'outside.pst')), false);
  assert.equal(lstatSync(join(hub, 'link.pst')).isSymbolicLink(), true);
  assert.equal(readFileSync(join(hub, 'more', 'v2.pst'), 'utf8'), 'valve');
});

test('only a station file inside the hub is renamed or deleted', t => {
  const {base, hub} = makeHub(t);
  mkdirSync(join(base, 'other'));
  writeFileSync(join(base, 'other', 'a.pst'), 'a');
  writeFileSync(join(hub, 'note.md'), 'note');
  symlinkSync(join(base, 'other'), join(hub, 'out'));
  symlinkSync(join(base, 'other', 'a.pst'), join(hub, 'a.pst'));
  for (const bad of [
    '../other/a.pst',
    'out/a.pst',
    'a.pst',
    'note.md',
    'missing.pst',
    '.paperboat/x.pst',
    'node_modules/x.pst',
    'stations//valve.pst',
    '',
  ]) {
    assert.throws(() => trashHubStation(hub, bad), undefined, bad);
    assert.throws(() => renameHubStation(hub, bad, 'b.pst'), undefined, bad);
  }
  for (const bad of ['../b.pst', 'out/b.pst', 'b.md', '.paperboat/b.pst', '.git/b.pst'])
    assert.throws(() => renameHubStation(hub, 'pump.pst', bad), undefined, bad);
  assert.equal(readFileSync(join(base, 'other', 'a.pst'), 'utf8'), 'a');
  assert.equal(readFileSync(join(hub, 'pump.pst'), 'utf8'), 'pump');
});
