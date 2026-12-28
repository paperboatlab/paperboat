// New hub… on the computer that shares: `POST …/auth/hubs` is for the host of a hub there and nobody else, and what it
// says of a hub that wasn't made. The making itself is the service's (service.test.ts).
import {test, type TestContext} from 'node:test';
import assert from 'node:assert/strict';
import {NotMade, hubName} from '../src/make.ts';
import {shared} from './shared-hub.ts';

const made = {id: 'h_new', name: 'Pump Study', url: 'https://furuta.example/h/h_new/', code: 'ABCD-EFGH-JKLM'};

async function setup(t: TestContext) {
  const asked: [string, string][] = [];
  let fails: Error | undefined;
  const hubs = await shared(t, {
    make: async (name, maker) => {
      asked.push([name, maker]);
      if (fails) throw fails;
      return made;
    },
  });
  const host = await hubs.hostOf(hubs.b, 'Mika');
  const invite = async (may: 'edit' | 'run', name: string) => hubs.comeIn((await hubs.invite(host, {may}, 'b')).code, name);
  return {...hubs, asked, host, edits: await invite('edit', 'Ada'), runs: await invite('run', 'Jonas'), fail: (e: Error) => (fails = e)};
}

test('only the host of a hub has a new one made, by name and in their own name', async t => {
  const s = await setup(t);
  const at = '/h/b/auth/hubs',
    json = {name: 'Pump Study'};
  for (const cookie of [undefined, 'pb_b=' + 'f'.repeat(64)]) assert.ok([401, 403].includes((await s.ask(at, {json, cookie})).status));
  for (const cookie of [s.edits, s.runs]) assert.equal((await s.ask(at, {json, cookie})).status, 403);
  // the host of another hub is nobody here
  assert.ok([401, 403].includes((await s.ask(at, {json, cookie: await s.hostOf(s.a, 'Rae')})).status));
  assert.deepEqual(s.asked, []);
  const answer = await s.ask(at, {json, cookie: s.host});
  assert.deepEqual([answer.status, answer.body], [200, made]);
  assert.deepEqual(s.asked, [['Pump Study', 'Mika']]);
});

test('it takes a change only as application/json from the hub’s own address, with the name alone', async t => {
  const s = await setup(t);
  const at = '/h/b/auth/hubs',
    cookie = s.host;
  assert.equal((await s.ask(at, {cookie})).status, 405);
  assert.equal((await s.ask(at, {cookie, body: 'name=x', headers: {'content-type': 'application/x-www-form-urlencoded'}})).status, 415);
  assert.equal((await s.ask(at, {cookie, json: {name: 'x'}, headers: {origin: 'https://elsewhere.example'}})).status, 403);
  assert.equal((await s.ask(at, {cookie, json: {name: 'x', folder: '/etc'}})).status, 400);
  assert.equal((await s.ask(at, {cookie, json: {name: 7}})).status, 400);
  assert.equal((await s.ask(at + '/h_new', {cookie, json: {name: 'x'}})).status, 404);
  assert.deepEqual(s.asked, []);
});

test('a hub shared from a folder makes none, and only a host who can is told of it', async t => {
  const s = await setup(t);
  const rae = await s.hostOf(s.a, 'Rae');
  assert.equal((await s.ask('/h/a/auth/hubs', {cookie: rae, json: {name: 'x'}})).status, 404);
  const tells = async (cookie: string, hub: string) => (await s.ask(`/h/${hub}/api/launcher/health`, {cookie})).body.makesHubs;
  assert.deepEqual(
    [await tells(s.host, 'b'), await tells(s.edits, 'b'), await tells(s.runs, 'b'), await tells(rae, 'a')],
    [true, undefined, undefined, undefined],
  );
});

test('a refusal is said in its sentence, and any other failure without what the computer said', async t => {
  const s = await setup(t);
  const logged: string[] = [];
  t.mock.method(console, 'error', (line: string) => void logged.push(line));
  const ask = async () => {
    const answer = await s.ask('/h/b/auth/hubs', {cookie: s.host, json: {name: 'Pump Study'}});
    return [answer.status, answer.body];
  };
  s.fail(new NotMade(409, 'There is already something at ~/Hubs/Pump Study on the server. Pick another name.'));
  assert.deepEqual(await ask(), [409, {error: 'There is already something at ~/Hubs/Pump Study on the server. Pick another name.'}]);
  s.fail(new Error("ENOSPC: no space left on device, mkdir '/home/mara/Hubs/Pump Study'"));
  assert.deepEqual(await ask(), [500, {error: 'The server couldn’t make the hub. Its log says why.'}]);
  assert.match(logged.join('\n'), /no space left/);
});

test('a hub’s name is what `hub new` takes, and nothing that could be another folder or an option', () => {
  assert.equal(hubName('  Pump Study Ω '), 'Pump Study Ω');
  assert.equal(hubName('.hidden'), '.hidden');
  for (const name of [
    '',
    ' ',
    '.',
    '..',
    '../x',
    'a/b',
    'a\\b',
    'a"b',
    'a\nb',
    'a\u0000b',
    'a\ud800',
    '-x',
    '--json',
    'n'.repeat(101),
    'Ω'.repeat(51),
  ])
    assert.throws(() => hubName(name), NotMade, JSON.stringify(name));
});
