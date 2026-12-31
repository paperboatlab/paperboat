// Who belongs to a shared hub: the people, the invitations, the host's links and the sessions, kept in
// <Paperboat's home>/shared/<hub id>/people.json. The rules are here and no HTTP is. One process writes the file, and what
// a call changed is on the disk before the call returns.
import {createHash, randomBytes, randomInt} from 'node:crypto';
import {
  chmodSync,
  closeSync,
  constants,
  fsyncSync,
  lstatSync,
  mkdirSync,
  openSync,
  readdirSync,
  readFileSync,
  renameSync,
  rmSync,
  writeFileSync,
} from 'node:fs';
import {join} from 'node:path';

/** `edit`: read and write everything in the hub. `run`: that, and run code. */
export type May = 'edit' | 'run';
export type Via = 'app' | 'browser';
/** For how many days an invitation works; null: until it is taken back. */
export type Days = 1 | 7 | 30 | null;
/** `hash`: of the token the browser keeps. `code`: the gateway's mark of the developer code it was made with, when it was. */
export type Session = {hash: string; made: string; seen: string; via: Via; code?: string};
export type Person = {
  id: string;
  name: string;
  color: number;
  role: 'host' | 'guest';
  may: May;
  joined: string;
  seen: string;
  sessions: Session[];
};
/** The code is kept in clear: the link is copied again later. `used`: who came with it. `looked`: somebody who was not in
 *  the hub has seen it open. */
export type Invitation = {
  id: string;
  code: string;
  many: boolean;
  may: May;
  until: string | null;
  made: string;
  used: string[];
  looked?: true;
};
/** Only the hash: the link is shown once. `used`: who came with it. */
export type HostLink = {hash: string; until: string; made: string; used?: string};
type Data = {version: 1; people: Person[]; invitations: Invitation[]; hostLinks: HostLink[]};
/** A session of somebody the host took out, so that its browser hears who did it. `person`: who they were; `by`: who did. */
type Removal = {hash: string; person: string; by: string; made: string};

/** What a code is good for. No link at all is one that is unknown, ran out or was taken back. */
export type Link = {kind: 'host' | 'guest'; state: 'open' | 'used'; may: May};
export type Joined = {person: Person; token: string};

/** The file is there and can't be taken at its word, so it stays as it is. The message names it. */
export class PeopleUnreadable extends Error {}
/** A change could not be written, so nothing of it was made. */
export class PeopleUnwritten extends Error {}

export const DAY = 86_400_000;
/** A session that nobody has used for so long is over. */
export const IDLE = 400 * DAY;
const MOST = {people: 200, open: 100, invitations: 300, hostLinks: 20, sessions: 20, removed: 1000, name: 30, bytes: 8 << 20};
/** The kit has five person colours. The host's is the first. */
const COLORS = [1, 2, 3, 4, 5];
const GUEST_COLORS = COLORS.slice(1);
/** No 0 and O, no 1, I and L, no U: what is read out or typed again stays the same. */
const LETTERS = 'ABCDEFGHJKMNPQRSTVWXYZ23456789';
const CODE = new RegExp(`^[${LETTERS}]{12}$`);

export const digest = (secret: string) => createHash('sha256').update(secret).digest('base64url');
const newId = () => randomBytes(16).toString('base64url');
const newToken = () => randomBytes(32).toString('base64url');
const grouped = (letters: string) => `${letters.slice(0, 4)}-${letters.slice(4, 8)}-${letters.slice(8)}`;
const newCode = () => grouped(Array.from({length: 12}, () => LETTERS[randomInt(LETTERS.length)]).join(''));

/** A link's code as typed, small letters and missing hyphens too; nothing when it isn't one. */
export function linkCode(typed: unknown) {
  if (typeof typed !== 'string' || typed.length > 64) return;
  const letters = typed.replace(/[\s-]/g, '').toUpperCase();
  return CODE.test(letters) ? grouped(letters) : undefined;
}

/**
 * What doesn't show or turns text around, and the letters that are blank. Not the zero-width joiner and non-joiner:
 * Persian words and joined emoji are written with them.
 */
const UNSEEN = /(?![\u200C\u200D])[\p{C}\p{Zl}\p{Zp}<>\u115F\u1160\u3164\uFFA0]/gu;

/** A name on one line, without what doesn't show; nothing when no name of 1 to 30 characters is left. */
export function personName(typed: unknown) {
  if (typeof typed !== 'string' || typed.length > 1000) return;
  const name = typed
    .normalize('NFC')
    .replace(UNSEEN, ' ')
    // a joiner stays between two characters, and one of them is enough
    .replace(/([\u200C\u200D])[\u200C\u200D]+/g, '$1')
    .replace(/(?<=^|\s)[\u200C\u200D]|[\u200C\u200D](?=\s|$)/g, '')
    .replace(/\s+/g, ' ')
    .trim();
  // something to see: a letter, a digit or an emoji, a flag too
  return /[\p{L}\p{N}\p{Extended_Pictographic}\p{Regional_Indicator}]/u.test(name) && [...name].length <= MOST.name ? name : undefined;
}

type Fields = Record<string, (value: unknown) => boolean>;
const text = (v: unknown) => typeof v === 'string' && v.length > 0;
const time = (v: unknown) => typeof v === 'string' && !Number.isNaN(Date.parse(v));
const oneOf =
  (...all: unknown[]) =>
  (v: unknown) =>
    all.includes(v);
const maybe = (check: (v: unknown) => boolean) => (v: unknown) => v === undefined || check(v);
const list = (check: (v: unknown) => boolean) => (v: unknown) => Array.isArray(v) && v.every(check);
/** An object with these fields and no other: one it doesn't know would be lost at the next write. */
const shape = (fields: Fields) => (v: unknown) =>
  !!v &&
  typeof v === 'object' &&
  !Array.isArray(v) &&
  Object.keys(v).every(key => Object.hasOwn(fields, key)) &&
  Object.entries(fields).every(([key, check]) => check((v as Record<string, unknown>)[key]));

const session = shape({hash: text, made: time, seen: time, via: oneOf('app', 'browser'), code: maybe(text)});
const fileShape = shape({
  version: oneOf(1),
  people: list(
    shape({
      id: text,
      name: text,
      color: oneOf(...COLORS),
      role: oneOf('host', 'guest'),
      may: oneOf('edit', 'run'),
      joined: time,
      seen: time,
      sessions: list(session),
    }),
  ),
  invitations: list(
    shape({
      id: text,
      code: v => linkCode(v) === v,
      many: oneOf(true, false),
      may: oneOf('edit', 'run'),
      until: v => v === null || time(v),
      made: time,
      used: list(text),
      looked: maybe(oneOf(true)),
    }),
  ),
  hostLinks: list(shape({hash: text, until: time, made: time, used: maybe(text)})),
});

/** A folder of its own, closed to others; a link there would lead the file elsewhere. */
function folder(path: string) {
  try {
    mkdirSync(path, {mode: 0o700});
  } catch (error) {
    if ((error as NodeJS.ErrnoException).code !== 'EEXIST') throw error;
  }
  if (!lstatSync(path).isDirectory()) throw new PeopleUnreadable(`${path} is a link or a file, not a folder. It is left as it is.`);
  chmodSync(path, 0o700);
}

function read(file: string): Data | undefined {
  const found = lstatSync(file, {throwIfNoEntry: false});
  if (!found) return;
  const unreadable = (why: string) => new PeopleUnreadable(`${file} ${why} It is left as it is.`);
  if (!found.isFile()) throw unreadable('is a link or a folder, not a file.');
  if (found.size > MOST.bytes) throw unreadable('is damaged.');
  const fd = openSync(file, constants.O_RDONLY | (constants.O_NOFOLLOW ?? 0));
  let data: unknown;
  try {
    data = JSON.parse(readFileSync(fd, 'utf8'));
  } catch {
    throw unreadable('is damaged.');
  } finally {
    closeSync(fd);
  }
  const version = (data as {version?: unknown} | null)?.version;
  if (typeof version === 'number' && version > 1) throw unreadable('was written by a newer Paperboat. Update Paperboat.');
  if (!fileShape(data)) throw unreadable('is damaged.');
  return data as Data;
}

const removedShape = shape({version: oneOf(1), removed: list(shape({hash: text, person: text, by: text, made: time}))});
/** The removals on the disk; none where the file can't be taken at its word: that only loses who did it. */
function removals(file: string): Removal[] {
  try {
    const found = lstatSync(file);
    if (!found.isFile() || found.size > MOST.bytes) return [];
    const data: unknown = JSON.parse(readFileSync(file, 'utf8'));
    return removedShape(data) ? (data as {removed: Removal[]}).removed : [];
  } catch {
    return [];
  }
}

const isOpen = (i: Invitation, now: number) => (i.until === null || Date.parse(i.until) > now) && (i.many || !i.used.length);
/** The entries over `most` that may go, the oldest first. */
function trim<T>(entries: T[], most: number, may: (entry: T) => boolean) {
  for (let i = 0; entries.length > most && i < entries.length; )
    if (may(entries[i])) entries.splice(i, 1);
    else i++;
}

export class PeopleStore {
  #folders: string[];
  #file: string;
  #data: Data;
  #removed: Removal[];
  #now: () => number;
  /** When each session was last used; the file has it to the day. */
  #used = new Map<string, number>();
  /** Signed out, and still in the file because that could not be written. */
  #ended = new Set<string>();

  private constructor(folders: string[], data: Data, now: () => number) {
    this.#folders = folders;
    this.#file = join(folders[folders.length - 1], 'people.json');
    this.#data = data;
    this.#removed = removals(this.#beside('removed.json'));
    this.#now = now;
  }

  /** `<home>/shared/` and the hub's folder in it, made where they are not. Throws `PeopleUnreadable`. */
  static folders(home: string, hub: string) {
    if (!/^[a-zA-Z0-9_-]+$/.test(hub)) throw Error('Invalid hub');
    mkdirSync(home, {recursive: true});
    const folders = [join(home, 'shared'), join(home, 'shared', hub)];
    for (const path of folders) folder(path);
    return folders;
  }

  /**
   * The people of the hub `hub`, in `<home>/shared/<hub>/`, for the one process that writes them. Throws
   * `PeopleUnreadable`; nothing is written here.
   */
  static open(home: string, hub: string, now: () => number = Date.now) {
    const folders = PeopleStore.folders(home, hub);
    // what a crash left of a write: the codes are in it in clear
    for (const name of readdirSync(folders[1]))
      if (/^(people|removed)\.json\.[0-9a-f]{16}$/.test(name)) rmSync(join(folders[1], name), {force: true});
    const data = read(join(folders[1], 'people.json')) ?? {version: 1, people: [], invitations: [], hostLinks: []};
    return new PeopleStore(folders, data, now);
  }

  /**
   * What the code is good for in the hub `hub`, for who doesn't hold its people: nothing is made, written or removed,
   * since another process may be writing them. Throws `PeopleUnreadable`.
   */
  static linkIn(home: string, hub: string, code: string, now: () => number = Date.now) {
    const folder = join(home, 'shared', hub);
    const data = read(join(folder, 'people.json'));
    return data && new PeopleStore([folder], data, now).link(code);
  }

  /**
   * Whether the hub `hub` keeps the sign-in `hash`, for who doesn't hold its people, as `linkIn`. Throws
   * `PeopleUnreadable`.
   */
  static keeps(home: string, hub: string, hash: string, now: () => number = Date.now) {
    if (!/^[a-zA-Z0-9_-]+$/.test(hub)) return false;
    const folder = join(home, 'shared', hub);
    const data = read(join(folder, 'people.json'));
    return !!data && !!new PeopleStore([folder], data, now).session(hash);
  }

  #beside(name: string) {
    return join(this.#folders[this.#folders.length - 1], name);
  }

  /** Beside and renamed, so that the file is always whole, and never through a link. */
  #write(data: unknown, file = this.#file) {
    const beside = file + '.' + randomBytes(8).toString('hex');
    try {
      for (const path of this.#folders) folder(path);
      const fd = openSync(beside, 'wx', 0o600);
      try {
        writeFileSync(fd, JSON.stringify(data));
        fsyncSync(fd);
      } finally {
        closeSync(fd);
      }
      renameSync(beside, file);
    } catch (error) {
      try {
        rmSync(beside, {force: true});
      } catch {}
      const {code, message} = error as NodeJS.ErrnoException;
      throw new PeopleUnwritten(code ? `Who is in the hub could not be written to ${file} (${code}).` : message);
    }
    // the new name itself; where a folder can't be opened so (Windows), the system sees to it
    try {
      const fd = openSync(this.#folders[this.#folders.length - 1], 'r');
      try {
        fsyncSync(fd);
      } finally {
        closeSync(fd);
      }
    } catch {}
  }

  /** `edit` on a copy, which is kept only once it is written: a write that fails changes nothing. */
  #change<T>(edit: (data: Data) => T) {
    const next = structuredClone(this.#data);
    const result = edit(next);
    this.#write(next);
    this.#data = next;
    return result;
  }

  #iso(ms = this.#now()) {
    return new Date(ms).toISOString();
  }

  /** Everybody, the first to join first. For reading only. */
  people(): readonly Person[] {
    return this.#data.people;
  }

  person(id: string) {
    return this.#data.people.find(p => p.id === id);
  }

  host() {
    return this.#data.people.find(p => p.role === 'host');
  }

  summary() {
    return {people: this.#data.people.length, host: !!this.host()};
  }

  everyGuestMayRun() {
    return this.#data.people.every(p => p.may === 'run');
  }

  #idle(s: Session) {
    return this.#now() - Math.max(Date.parse(s.seen), this.#used.get(s.hash) ?? 0) > IDLE;
  }

  /**
   * The person and the session that has this hash (`digest` of the token); none once it was signed out or nobody used it
   * for 400 days, whether or not that could be written down.
   */
  session(hash: string) {
    if (this.#ended.has(hash)) return;
    for (const person of this.#data.people) {
      const found = person.sessions.find(s => s.hash === hash);
      if (found) return this.#idle(found) ? undefined : {person, session: found};
    }
  }

  /** When this person was last here. */
  seen(person: Person) {
    return this.#iso(Math.max(Date.parse(person.seen), ...person.sessions.map(s => this.#used.get(s.hash) ?? 0)));
  }

  /**
   * A session is used now. True once a day, when that is written: the time to give the cookie its days again. `answered`
   * false: no cookie can go with what is asked, so the day is left for a request that can take it.
   */
  touch(hash: string, answered = true) {
    const found = this.session(hash);
    if (!found) return false;
    const now = this.#now();
    this.#used.set(hash, now);
    if (!answered || now - Date.parse(found.session.seen) < DAY) return false;
    this.#change(data => {
      for (const person of data.people) for (const s of person.sessions) if (s.hash === hash) person.seen = s.seen = this.#iso(now);
    });
    return true;
  }

  #session(person: Person, via: Via, code?: string) {
    const token = newToken();
    const now = this.#iso();
    person.sessions.push({hash: digest(token), made: now, seen: now, via, ...(code ? {code} : {})});
    // they are in the order they were made: the oldest goes
    if (person.sessions.length > MOST.sessions) person.sessions.splice(0, person.sessions.length - MOST.sessions);
    person.seen = now;
    return token;
  }

  #person(data: Data, name: string, role: Person['role'], may: May) {
    const worn = (color: number) => data.people.filter(p => p.color === color).length;
    const color = role === 'host' ? COLORS[0] : GUEST_COLORS.reduce((least, c) => (worn(c) < worn(least) ? c : least));
    const now = this.#iso();
    const person: Person = {id: newId(), name, color, role, may, joined: now, seen: now, sessions: []};
    data.people.push(person);
    return person;
  }

  #hostLink(data: Data, code: string) {
    const hash = digest(code);
    return data.hostLinks.find(l => l.hash === hash && Date.parse(l.until) > this.#now());
  }

  #invitation(data: Data, code: string) {
    return data.invitations.find(i => i.code === code && (i.until === null || Date.parse(i.until) > this.#now()));
  }

  /** What the code `code` (as `linkCode` gives it) is good for. */
  link(code: string): Link | undefined {
    const host = this.#hostLink(this.#data, code);
    if (host) return {kind: 'host', state: host.used ? 'used' : 'open', may: 'run'};
    const invitation = this.#invitation(this.#data, code);
    if (invitation) return {kind: 'guest', state: isOpen(invitation, this.#now()) ? 'open' : 'used', may: invitation.may};
  }

  /** The link of an invitation was seen open by somebody who is not in the hub: it is in other hands now. */
  lookedAt(code: string) {
    const found = this.#invitation(this.#data, code);
    if (!found || found.looked || !isOpen(found, this.#now())) return;
    this.#change(data => {
      this.#invitation(data, code)!.looked = true;
    });
  }

  /**
   * Come in with a link, in one step: of two at the same moment one joins and the other hears `used`. A host link makes
   * the host, and a later one gives the same person one session more.
   */
  take(code: string, typed: unknown, via: Via): Joined | 'off' | 'used' | 'name' | 'full' {
    const link = this.link(code);
    if (!link) return 'off';
    if (link.state === 'used') return 'used';
    const host = link.kind === 'host' ? this.host() : undefined;
    const name = host ? host.name : personName(typed);
    if (!name) return 'name';
    if (!host && this.#data.people.length >= MOST.people) return 'full';
    return this.#change(data => {
      let person = data.people.find(p => p.id === host?.id);
      // by the code alone: that it works was just seen, and the clock has moved on since
      if (link.kind === 'host') {
        person ??= this.#person(data, name, 'host', 'run');
        data.hostLinks.find(l => l.hash === digest(code))!.used = person.id;
      } else {
        const invitation = data.invitations.find(i => i.code === code)!;
        person = this.#person(data, name, 'guest', invitation.may);
        invitation.used.push(person.id);
        invitation.used.splice(0, invitation.used.length - MOST.people);
      }
      return {person, token: this.#session(person, via)};
    });
  }

  /** A guest who came with the developer code, whose digest is `code`. */
  guest(typed: unknown, may: May, via: Via, code: string): Joined | 'name' | 'full' {
    const name = personName(typed);
    if (!name) return 'name';
    if (this.#data.people.length >= MOST.people) return 'full';
    return this.#change(data => {
      const person = this.#person(data, name, 'guest', may);
      return {person, token: this.#session(person, via, code)};
    });
  }

  /** The host of a hub that was made for them, before they have come in: their links then add their sessions. */
  makeHost(name: string) {
    if (!this.host()) this.#change(data => void this.#person(data, name, 'host', 'run'));
  }

  /** A link that makes its opener the host, once, for `ms`. */
  hostLink(ms = DAY) {
    const code = newCode();
    const until = this.#iso(this.#now() + ms);
    this.#change(data => {
      data.hostLinks.push({hash: digest(code), until, made: this.#iso()});
      data.hostLinks.splice(0, data.hostLinks.length - MOST.hostLinks);
    });
    return {code, until};
  }

  /** The invitations that still let somebody in. */
  invitations(): readonly Invitation[] {
    return this.#data.invitations.filter(i => isOpen(i, this.#now()));
  }

  #until(days: Days) {
    return days === null ? null : this.#iso(this.#now() + days * DAY);
  }

  invite(of: {many: boolean; may: May; days: Days}): Invitation | 'full' {
    if (this.invitations().length >= MOST.open) return 'full';
    return this.#change(data => {
      const invitation: Invitation = {
        id: newId(),
        code: newCode(),
        many: of.many,
        may: of.may,
        until: this.#until(of.days),
        made: this.#iso(),
        used: [],
      };
      data.invitations.push(invitation);
      // those that were used up are kept to say so, but not without end
      trim(data.invitations, MOST.invitations, i => !isOpen(i, this.#now()));
      return invitation;
    });
  }

  /** Changes an invitation; `days` counts from now. */
  changeInvitation(id: string, to: {many?: boolean; may?: May; days?: Days}): Invitation | 'full' | undefined {
    const now = this.#now();
    const found = this.#data.invitations.find(i => i.id === id && (i.until === null || Date.parse(i.until) > now));
    if (!found) return;
    // one that was used up and is for several people now is open again
    if (!isOpen(found, now) && to.many && this.invitations().length >= MOST.open) return 'full';
    return this.#change(data => {
      const invitation = data.invitations.find(i => i.id === id)!;
      invitation.many = to.many ?? invitation.many;
      invitation.may = to.may ?? invitation.may;
      if (to.days !== undefined) invitation.until = this.#until(to.days);
      return invitation;
    });
  }

  takeBack(id: string) {
    if (!this.#data.invitations.some(i => i.id === id)) return false;
    this.#change(data => {
      data.invitations = data.invitations.filter(i => i.id !== id);
    });
    return true;
  }

  /** The invitation this person came with, until it is taken back or has run out. */
  cameWith(id: string) {
    const now = this.#now();
    return this.#data.invitations.find(i => i.used.includes(id) && (i.until === null || Date.parse(i.until) > now));
  }

  /** `host`: theirs is not to be changed. */
  setMay(id: string, may: May): Person | 'host' | undefined {
    const person = this.person(id);
    if (!person || person.role === 'host') return person && 'host';
    return this.#change(data => Object.assign(data.people.find(p => p.id === id)!, {may}));
  }

  /** Takes somebody out, with every session of theirs; never the host. */
  remove(id: string): Person | 'host' | undefined {
    const person = this.person(id);
    if (!person || person.role === 'host') return person && 'host';
    this.#change(data => {
      data.people = data.people.filter(p => p.id !== id);
    });
    return person;
  }

  /** Who took out whoever had this session; nothing for any other. */
  removedBy(hash: string) {
    return this.#removed.find(r => r.hash === hash)?.by;
  }

  /** `by` took this person out: kept for their sessions, over a restart too. */
  tookOut(person: Person, by: string) {
    const made = this.#iso();
    this.#keepRemoved([...this.#removed, ...person.sessions.map(({hash}) => ({hash, person: person.id, by, made}))]);
  }

  /** Whoever had this session was invited again and has come in: their removal is said no more, to any session of theirs. */
  cameBack(hash: string) {
    const person = this.#removed.find(r => r.hash === hash)?.person;
    if (person !== undefined) this.#keepRemoved(this.#removed.filter(r => r.person !== person));
  }

  /** In a file of its own, as `people.json` takes no field it doesn't know. None outlasts the cookie it is about. */
  #keepRemoved(next: Removal[]) {
    this.#removed = next.filter(r => this.#now() - Date.parse(r.made) < IDLE).slice(-MOST.removed);
    this.#write({version: 1, removed: this.#removed}, this.#beside('removed.json'));
  }

  /** Ends the sessions that `over` picks. A guest without another one leaves; the host stays. */
  #end(over: (s: Session) => boolean) {
    if (!this.#data.people.some(p => p.sessions.some(over))) return;
    this.#change(data => {
      data.people = data.people.filter(p => {
        const before = p.sessions.length;
        p.sessions = p.sessions.filter(s => !over(s));
        return p.role === 'host' || p.sessions.length > 0 || before === 0;
      });
    });
  }

  /** Signs one session out. */
  end(hash: string) {
    this.#ended.add(hash);
    this.#end(s => this.#ended.has(s.hash));
    this.#ended.clear();
  }

  /** Lets go of what ran out: links, sessions nobody used for 400 days, and the sessions that `over` says are over. */
  prune(over: (s: Session) => boolean = () => false) {
    const now = this.#now();
    this.#end(s => this.#ended.has(s.hash) || this.#idle(s) || over(s));
    this.#ended.clear();
    const ran = (l: {until: string | null}) => l.until !== null && Date.parse(l.until) <= now;
    if (this.#data.invitations.some(ran) || this.#data.hostLinks.some(ran))
      this.#change(data => {
        data.invitations = data.invitations.filter(i => !ran(i));
        data.hostLinks = data.hostLinks.filter(l => !ran(l));
      });
  }
}
