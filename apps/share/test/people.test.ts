// The people of a shared hub as they are kept: links taken once, everything on the disk before the call returns, and a
// file that can't be taken at its word left as it is.
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {mkdirSync, mkdtempSync, readdirSync, readFileSync, realpathSync, rmSync, statSync, symlinkSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {DAY, digest, linkCode, PeopleStore, PeopleUnreadable, PeopleUnwritten, personName, type Joined} from '../src/people.ts';

function home(t: TestContext) {
  const dir = realpathSync(mkdtempSync(join(tmpdir(), 'people-')));
  t.after(() => rmSync(dir, {recursive: true, force: true}));
  return dir;
}
const file = (dir: string) => join(dir, 'shared', 'h_furuta', 'people.json');
type Stored = {people: {name: string}[]; invitations: {code: string; used: string[]}[]; hostLinks: {used?: string}[]};
const onDisk = (dir: string) => JSON.parse(readFileSync(file(dir), 'utf8')) as Stored;

/** A store whose clock the test moves. */
function store(t: TestContext, dir = home(t)) {
  let now = Date.parse('2030-01-01T12:00:00Z');
  const clock = () => now;
  return {
    dir,
    people: PeopleStore.open(dir, 'h_furuta', clock),
    later: (ms: number) => (now += ms),
    again: () => PeopleStore.open(dir, 'h_furuta', clock),
  };
}
function joined(answer: unknown) {
  assert.equal(typeof answer, 'object', String(answer));
  return answer as Joined;
}
function invite(people: PeopleStore, of: Partial<Parameters<PeopleStore['invite']>[0]> = {}) {
  const invitation = people.invite({many: false, may: 'edit', days: 7, ...of});
  assert.equal(typeof invitation, 'object');
  return invitation as Exclude<typeof invitation, 'full'>;
}

test('a link for one person lets one in, also when two take it at the same moment', async t => {
  const {people, dir} = store(t);
  const {code} = invite(people);
  const both = await Promise.all(['Ada', 'Jonas'].map(async name => people.take(code, name, 'browser')));
  assert.equal(joined(both[0]).person.name, 'Ada');
  assert.equal(both[1], 'used');
  assert.deepEqual(
    onDisk(dir).people.map(p => p.name),
    ['Ada'],
  );
  assert.deepEqual(people.link(code), {kind: 'guest', state: 'used', may: 'edit'});
  assert.deepEqual(people.invitations(), []);
});

test('what a call changed is on the disk when it returns, and a write that fails changes nothing', t => {
  const {people, dir, again} = store(t);
  const invitation = invite(people, {many: true, may: 'run'});
  assert.deepEqual(
    onDisk(dir).invitations.map(i => i.code),
    [invitation.code],
  );
  const ada = joined(people.take(invitation.code, 'Ada', 'app'));
  assert.deepEqual(
    onDisk(dir).people.map(p => p.name),
    ['Ada'],
  );
  assert.deepEqual(onDisk(dir).invitations[0].used, [ada.person.id]);
  assert.equal(again().session(digest(ada.token))?.person.name, 'Ada');
  // a folder where the file has to go: no write can take its place
  rmSync(file(dir));
  mkdirSync(file(dir));
  assert.throws(() => people.take(invitation.code, 'Jonas', 'browser'));
  assert.throws(() => people.setMay(ada.person.id, 'edit'));
  assert.deepEqual(
    people.people().map(p => [p.name, p.may]),
    [['Ada', 'run']],
  );
  assert.equal(people.invitations()[0].used.length, 1);
  assert.deepEqual(readdirSync(join(dir, 'shared', 'h_furuta')), ['people.json']); // nothing is left beside it
});

test('a damaged file, or one from a later version, is kept and named and never written over', t => {
  const dir = home(t);
  store(t, dir);
  const later = JSON.stringify({version: 2, people: [], invitations: [], hostLinks: [], groups: []});
  const bad = [
    '{"version":1,"people":[',
    'null',
    '{"version":1,"people":{},"invitations":[],"hostLinks":[]}',
    '{"version":1,"people":[{"id":"x"}],"invitations":[],"hostLinks":[]}',
    // a field this version doesn't have would be lost at the next write
    '{"version":1,"people":[],"invitations":[],"hostLinks":[],"groups":[]}',
    later,
  ];
  for (const text of bad) {
    writeFileSync(file(dir), text);
    assert.throws(
      () => PeopleStore.open(dir, 'h_furuta'),
      (e: Error) => {
        assert.ok(e instanceof PeopleUnreadable);
        assert.ok(e.message.startsWith(file(dir) + ' '), e.message);
        assert.match(e.message, text === later ? /newer Paperboat/ : /is damaged/);
        return true;
      },
      text,
    );
    assert.equal(readFileSync(file(dir), 'utf8'), text);
  }
});

test('a link in the path is refused, and what it leads to is left alone', t => {
  const elsewhere = home(t);
  writeFileSync(join(elsewhere, 'theirs'), 'theirs');
  for (const at of ['shared', 'shared/h_furuta', 'shared/h_furuta/people.json']) {
    const dir = home(t);
    mkdirSync(join(dir, at, '..'), {recursive: true});
    symlinkSync(at.endsWith('.json') ? join(elsewhere, 'theirs') : elsewhere, join(dir, at));
    assert.throws(() => PeopleStore.open(dir, 'h_furuta'), PeopleUnreadable, at);
    assert.deepEqual(readdirSync(elsewhere), ['theirs']);
    assert.equal(readFileSync(join(elsewhere, 'theirs'), 'utf8'), 'theirs');
  }
});

test('a link put in the way while the hub is shared gets nothing written through it', t => {
  const {people, dir} = store(t);
  const elsewhere = home(t);
  writeFileSync(join(elsewhere, 'theirs'), 'theirs');
  symlinkSync(join(elsewhere, 'theirs'), file(dir));
  invite(people);
  assert.equal(readFileSync(join(elsewhere, 'theirs'), 'utf8'), 'theirs'); // the name was replaced, not followed
  rmSync(join(dir, 'shared', 'h_furuta'), {recursive: true});
  symlinkSync(elsewhere, join(dir, 'shared', 'h_furuta'));
  assert.throws(() => invite(people), PeopleUnwritten);
  assert.deepEqual(readdirSync(elsewhere), ['theirs']);
});

test('a restart keeps everybody signed in, and the files are closed to others', t => {
  const {people, dir, again} = store(t);
  const host = joined(people.take(people.hostLink().code, 'Mika', 'app'));
  const ada = joined(people.take(invite(people).code, 'Ada', 'browser'));
  const after = again();
  for (const [token, name, role] of [
    [host.token, 'Mika', 'host'],
    [ada.token, 'Ada', 'guest'],
  ]) {
    const found = after.session(digest(token));
    assert.deepEqual([found?.person.name, found?.person.role], [name, role]);
  }
  assert.deepEqual(after.summary(), {people: 2, host: true});
  for (const [path, mode] of [
    [join(dir, 'shared'), 0o700],
    [join(dir, 'shared', 'h_furuta'), 0o700],
    [file(dir), 0o600],
  ] as const)
    assert.equal(statSync(path).mode & 0o777, mode, path);
});

test('the file has no token and no host code; an invitation keeps its code, to be copied again', t => {
  const {people, dir} = store(t);
  const {code} = people.hostLink();
  const host = joined(people.take(code, 'Mika', 'app'));
  const invitation = invite(people, {many: true});
  const ada = joined(people.take(invitation.code, 'Ada', 'browser'));
  const text = readFileSync(file(dir), 'utf8');
  for (const secret of [code, code.replaceAll('-', ''), host.token, ada.token]) assert.ok(!text.includes(secret));
  assert.ok(text.includes(invitation.code));
});

test('a host link works once, for 24 hours, and a second one is the same person', t => {
  const {people, later} = store(t);
  const first = people.hostLink();
  const mika = joined(people.take(first.code, 'Mika', 'app'));
  assert.deepEqual([mika.person.role, mika.person.may], ['host', 'run']);
  assert.equal(people.take(first.code, 'Mika', 'app'), 'used');
  // the name typed the second time is not theirs to change, or anybody's
  const again = joined(people.take(people.hostLink().code, 'Somebody else', 'browser'));
  assert.deepEqual([again.person.id, again.person.name, again.person.sessions.length], [mika.person.id, 'Mika', 2]);
  const old = people.hostLink();
  later(DAY - 1);
  assert.equal(people.link(old.code)?.state, 'open');
  later(1);
  assert.equal(people.link(old.code), undefined);
  assert.equal(people.take(old.code, 'Mika', 'app'), 'off');
});

test('an invitation runs out on its day, one without a day only when it is taken back', t => {
  const {people, later} = store(t);
  const day = invite(people, {many: true, days: 1});
  const used = invite(people, {days: 30});
  const always = invite(people, {many: true, days: null});
  joined(people.take(used.code, 'Ada', 'browser'));
  assert.equal(people.take(used.code, 'Jonas', 'browser'), 'used');
  later(DAY);
  assert.equal(people.take(day.code, 'Jonas', 'browser'), 'off');
  assert.equal(people.changeInvitation(day.id, {days: 7}), undefined);
  later(29 * DAY);
  assert.equal(people.take(used.code, 'Jonas', 'browser'), 'off'); // used and ran out: nothing more is said of it
  joined(people.take(always.code, 'Jonas', 'browser'));
  assert.ok(people.takeBack(always.id));
  assert.equal(people.take(always.code, 'Kim', 'browser'), 'off');
  assert.equal(people.takeBack(always.id), false);
});

test('an invitation can be changed, and one that was used up works again for several', t => {
  const {people} = store(t);
  const one = invite(people);
  joined(people.take(one.code, 'Ada', 'browser'));
  const changed = people.changeInvitation(one.id, {many: true, may: 'run', days: null});
  assert.ok(changed && changed !== 'full');
  assert.deepEqual([changed.many, changed.may, changed.until, changed.used.length], [true, 'run', null, 1]);
  assert.equal(joined(people.take(one.code, 'Jonas', 'browser')).person.may, 'run');
  assert.equal(people.person(changed.used[0])?.may, 'edit'); // who came before keeps theirs
});

test('the 21st session of a person takes the place of the oldest', t => {
  const {people, later} = store(t);
  const tokens = [];
  for (let i = 0; i < 21; i++) {
    later(1000);
    tokens.push(joined(people.take(people.hostLink().code, 'Mika', 'app')).token);
  }
  assert.equal(people.host()!.sessions.length, 20);
  assert.equal(people.session(digest(tokens[0])), undefined);
  assert.ok(tokens.slice(1).every(token => people.session(digest(token))));
});

test('at most 200 people and 100 open invitations', t => {
  const {people} = store(t);
  const many = invite(people, {many: true});
  for (let i = 0; i < 200; i++) joined(people.take(many.code, 'Guest ' + i, 'browser'));
  assert.equal(people.take(many.code, 'One more', 'browser'), 'full');
  assert.equal(people.guest('One more', 'edit', 'browser', 'x'), 'full');
  assert.equal(people.take(people.hostLink().code, 'Mika', 'app'), 'full');
  for (let i = 1; i < 100; i++) invite(people);
  assert.equal(people.invite({many: false, may: 'edit', days: 7}), 'full');
});

test('a name is one line of 1 to 30 characters, and a code is read with small letters and without hyphens', () => {
  assert.equal(personName('  Ada \u202e\n\t Lovelace '), 'Ada Lovelace');
  assert.equal(personName('<script>alert(1)</script>'), 'script alert(1) /script');
  assert.equal(personName('é'.repeat(30)), 'é'.repeat(30));
  // a name of emoji alone is one, a flag too
  for (const name of ['👩\u200D💻', '🚀', '🇮🇹', '❤️']) assert.equal(personName(name), name);
  for (const typed of ['', '   ', '!!!', 'a'.repeat(31), 7, undefined]) assert.equal(personName(typed), undefined, String(typed));
  for (const typed of ['ABCD-EFGH-JKMN', 'abcdefghjkmn', ' abcd efgh-jkmn']) assert.equal(linkCode(typed), 'ABCD-EFGH-JKMN');
  for (const typed of ['ABCD-EFGH-JKM', 'ABCD-EFGH-JKM0', 'ABCD-EFGH-JKMI', 'x'.repeat(200), 12]) assert.equal(linkCode(typed), undefined);
});

test("the host's colour is the first, and a guest's is the one of the others that the fewest have", t => {
  const {people} = store(t);
  const many = invite(people, {many: true});
  for (const name of ['Ada', 'Jonas', 'Kim']) joined(people.take(many.code, name, 'browser'));
  joined(people.take(people.hostLink().code, 'Mika', 'app'));
  for (const name of ['Lea', 'Max']) joined(people.take(many.code, name, 'browser'));
  assert.deepEqual(
    people.people().map(p => p.color),
    [2, 3, 4, 1, 5, 2],
  );
});

test('an invitation keeps that its link was seen open', t => {
  const {people, dir, again} = store(t);
  const invitation = invite(people);
  assert.equal(invitation.looked, undefined);
  people.lookedAt(invitation.code);
  people.lookedAt('ABCD-EFGH-JKMN'); // no invitation of this hub
  assert.equal(again().invitations()[0].looked, true);
  const before = readFileSync(file(dir), 'utf8');
  people.lookedAt(invitation.code);
  assert.equal(readFileSync(file(dir), 'utf8'), before);
});

test('the host is never changed or taken out; a guest without a session leaves', t => {
  const {people, again} = store(t);
  const mika = joined(people.take(people.hostLink().code, 'Mika', 'app'));
  const ada = joined(people.take(invite(people).code, 'Ada', 'browser'));
  assert.equal(people.setMay(mika.person.id, 'edit'), 'host');
  assert.equal(people.remove(mika.person.id), 'host');
  assert.equal(people.setMay('nobody', 'edit'), undefined);
  assert.equal(people.remove('nobody'), undefined);
  assert.equal((people.setMay(ada.person.id, 'run') as {may: string}).may, 'run');
  assert.equal(people.everyGuestMayRun(), true);
  people.end(digest(mika.token));
  people.end(digest(ada.token));
  assert.deepEqual(
    again()
      .people()
      .map(p => [p.name, p.sessions.length]),
    [['Mika', 0]],
  );
});

test('a session is written as seen once a day, and is over after 400 days without use', t => {
  const {people, dir, later, again} = store(t);
  const ada = joined(people.take(invite(people).code, 'Ada', 'browser'));
  const hash = digest(ada.token);
  const written = () => readFileSync(file(dir), 'utf8');
  const before = written();
  later(DAY - 1);
  assert.equal(people.touch(hash), false);
  assert.equal(written(), before);
  assert.equal(Date.parse(people.seen(people.person(ada.person.id)!)) - Date.parse(ada.person.joined), DAY - 1);
  later(1);
  assert.equal(people.touch(hash), true);
  assert.notEqual(written(), before);
  assert.equal(people.touch(hash), false);
  later(400 * DAY);
  people.prune();
  assert.ok(people.session(hash));
  later(1);
  people.prune();
  assert.equal(people.session(hash), undefined);
  assert.deepEqual(again().people(), []);
});

test("the developer code's guests leave with their code", t => {
  const {people} = store(t);
  const ada = joined(people.guest('Ada', 'run', 'browser', 'first'));
  people.take(invite(people, {may: 'run'}).code, 'Jonas', 'browser');
  people.prune(s => s.code !== undefined && s.code !== 'second');
  assert.equal(people.session(digest(ada.token)), undefined);
  assert.deepEqual(
    people.people().map(p => p.name),
    ['Jonas'],
  );
});

test('a joiner between two characters stays in a name, and a name with nothing to see is none', () => {
  // Persian, and emoji that are joined to one
  for (const name of ['می\u200Cخواهم', 'Ada 👨\u200D💻', 'Ada ❤️\u200D🔥']) assert.equal(personName(name), name);
  assert.equal(personName('\u200CAda\u200D'), 'Ada');
  assert.equal(personName('Ada \u200D Lind'), 'Ada Lind');
  assert.equal(personName('A\u200D\u200D\u200Cda'), 'A\u200Dda');
  for (const blank of ['\u3164', '\u3164\u115F\u1160\uFFA0', '\u200D', ' \u200C ']) assert.equal(personName(blank), undefined);
  assert.equal(personName('Ada\u3164Lind'), 'Ada Lind');
  // what else doesn't show, or turns text around, still goes
  assert.equal(personName('Ada\u200B\u202ELind'), 'Ada Lind');
});

test('what a crash left beside the file is removed at the start: it has the codes in clear', t => {
  const {people, dir, again} = store(t);
  const invitation = invite(people);
  const folder = join(dir, 'shared', 'h_furuta');
  writeFileSync(join(folder, 'people.json.0123456789abcdef'), JSON.stringify({codes: [invitation.code]}));
  writeFileSync(join(folder, 'people.json.bak'), 'mine');
  assert.equal(again().invitations()[0].code, invitation.code);
  assert.deepEqual(readdirSync(folder).sort(), ['people.json', 'people.json.bak']);
});

test('a code is looked up without holding the people: nothing is made, and another’s write is left alone', t => {
  const dir = home(t);
  assert.equal(PeopleStore.linkIn(dir, 'h_furuta', 'AAAA-AAAA-AAAA'), undefined);
  assert.deepEqual(readdirSync(dir), []);
  const {code} = store(t, dir).people.hostLink();
  // the process that does hold them is in the middle of a write
  const beside = join(dir, 'shared', 'h_furuta', 'people.json.0123456789abcdef');
  writeFileSync(beside, 'half');
  assert.equal(PeopleStore.linkIn(dir, 'h_furuta', code, () => Date.parse('2030-01-01T13:00:00Z'))?.kind, 'host');
  assert.equal(readFileSync(beside, 'utf8'), 'half');
});

test('the host of a hub made for them has one place in it, whatever name comes with their link, which lasts a minute', t => {
  const {people, later} = store(t);
  people.makeHost('Mara');
  people.makeHost('Somebody');
  assert.deepEqual(
    people.people().map(p => [p.name, p.role, p.may, p.sessions.length]),
    [['Mara', 'host', 'run', 0]],
  );
  const {code} = people.hostLink(60_000);
  later(59_000);
  assert.equal(joined(people.take(code, 'Somebody Else', 'app')).person.name, 'Mara');
  const late = people.hostLink(60_000).code;
  later(61_000);
  assert.equal(people.take(late, 'Mara', 'app'), 'off');
  assert.equal(people.people().length, 1);
});
