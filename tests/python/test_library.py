"""What the fixtures can't hold: a symbolic link in a folder, the empty string written, a run written as it goes and
cut short, save() and load() for a script, the canonical manifest's corners."""

import datetime
import math
import os
import random
import shutil
import socket
import sys
import tempfile
import unittest
import zipfile
import zlib

import own_folders  # noqa: F401  a run's own folders, never the person's

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'runtimes', 'python', 'lib'))

from paperboat import _secrets, pbr, results  # noqa: E402

MANIFEST = {'created': datetime.datetime(2026, 12, 9, 14, 42, 9, tzinfo=datetime.timezone.utc),
            'origin': {'app': 'script', 'engine_version': 'python 3.12'}}


class Library(unittest.TestCase):
    VIA = r'^python \d'  # who writes a mark

    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix='pbr-lib-')

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def path(self, name):
        return os.path.join(self.tmp, name)

    def test_folder_with_a_link_is_refused(self):
        results.save(self.path('a.pbr'), {'t': [0.0], 'x': [1.0]}, MANIFEST, form='folder')
        os.symlink('tables/main.csv', self.path('a.pbr/link.csv'))
        with self.assertRaises(pbr.Refused) as e:
            pbr.open(self.path('a.pbr'))
        self.assertEqual(e.exception.reason, 'link')

    def test_cells(self):
        self.assertEqual(pbr.format_row(['', None, 'a,b', ' x', 'y ', 'q"', 'plain']),
                         '"",,"a,b"," x","y ","q""",plain\n')
        rows = list(pbr.iter_csv(['"",,"a,b"," x","y ","q""",plain\n']))
        self.assertEqual(rows, [['', None, 'a,b', ' x', 'y ', 'q"', 'plain']])
        with self.assertRaises(pbr.PbrError):
            list(pbr.iter_csv(['a"b,c\n']))
        with self.assertRaises(pbr.PbrError):
            list(pbr.iter_csv(['"open,c\n']))

    def test_save_and_load(self):
        path = self.path('run.pbr')
        results.save(path, {'t': [0, 0.5, 1], 'x': [1.0, -0.0, math.nan], 'on': [True, False, True],
                            'mode': ['', 'a', None]},
                     units={'x': 'm'}, title='A run', description='Two\nlines',
                     parameters=[{'kind': 'parameter', 'name': 'k', 'value': 2.5}],
                     log=[{'wall': datetime.datetime(2026, 1, 1, tzinfo=datetime.timezone.utc), 't': None,
                           'level': 'info', 'source': 'script', 'text': 'started'}])
        r = results.load(path)
        self.assertEqual(r.title, 'A run')
        self.assertEqual(r.origin['app'], 'script')
        self.assertIn('os', r.environment)
        self.assertEqual(r['x'].unit, 'm')
        self.assertEqual(r['x'].t, [0.0, 0.5, 1.0])
        self.assertEqual(math.copysign(1, r['x'].value[1]), -1)
        self.assertTrue(math.isnan(r['x'].value[2]))
        self.assertEqual(r['on'].value, [True, False, True])
        self.assertEqual(r['mode'].value, ['', 'a', None])
        self.assertEqual(r.parameters, [{'kind': 'parameter', 'name': 'k', 'value': '2.5', 'type': 'f64', 'unit': None,
                                         'path': None, 'description': None}])
        self.assertEqual(r.log[0]['wall'], '2026-01-01T00:00:00Z')
        self.assertEqual(set(r.check().values()), {'ok'})
        self.assertEqual(r.unknown, [])

    def test_a_run_as_it_goes_and_a_crash(self):
        target = self.path('live.pbr')
        m = dict(MANIFEST, results={'run': {'status': 'running', 'start': 0, 'stop': 2}})
        w = results.ResultsWriter(target, m)
        rows = w.open_table('main', ['t', 'x'])
        rows.append([0, 1.0])
        rows.append([1, 2.0])
        rows.flush()
        with open(self.path('.live.pbr.writing/tables/main.csv'), 'a') as f:
            f.write('1.5,2.')  # a row cut short, as a crash leaves it
        r = results.load(os.path.join(self.tmp, '.live.pbr.writing'))  # what a crash leaves is a results file
        self.assertTrue(r.stopped)
        self.assertEqual(r.columns('main'), {'t': [0.0, 1.0], 'x': [1.0, 2.0]})
        self.assertEqual(r.run['start'], 0.0)
        self.assertFalse(os.path.exists(target))
        w.abort()

    @unittest.skipUnless(os.name == 'posix', 'flock')
    def test_a_writer_holds_its_mark_while_it_writes(self):
        import fcntl
        w = results.ResultsWriter(self.path('live.pbr'), dict(MANIFEST))
        with open(self.path('.live.pbr.writing/.writer')) as f:
            self.assertEqual(f.read(), socket.gethostname())
            with self.assertRaises(BlockingIOError):  # what tells find that the run is being written (container.md 1.6)
                fcntl.flock(f, fcntl.LOCK_SH | fcntl.LOCK_NB)
        with pbr.open(self.path('.live.pbr.writing')) as container:
            self.assertNotIn('.writer', container.parts)
        w.close()
        self.assertEqual(os.listdir(self.tmp), ['live.pbr'])
        with pbr.open(self.path('live.pbr')) as container:
            self.assertNotIn('.writer', container.parts)

    def test_live_then_closed(self):
        target = self.path('live.pbr')
        w = results.ResultsWriter(target, dict(MANIFEST))
        rows = w.open_table('main', ['t', 'x'])
        for i in range(3):
            rows.append([i, i * 0.1])
        w.close()
        self.assertEqual(os.listdir(self.tmp), ['live.pbr'])
        r = results.load(target)
        self.assertEqual(r.state, 'complete')
        self.assertEqual(r.tables['main']['rows'], 3)
        self.assertEqual(r['x'].value, [0.0, 0.1, 0.2])

    def test_a_writing_folder_left_is_not_overwritten(self):
        target = self.path('x.pbr')
        w = results.ResultsWriter(target, dict(MANIFEST))
        with self.assertRaises(pbr.PbrError):
            results.ResultsWriter(target, dict(MANIFEST))
        w.abort()

    def test_rewrite_in_place(self):
        path = self.path('run.pbr')
        results.save(path, {'t': [0.0, 1.0], 'x': [1.0, 2.0]}, MANIFEST)
        before = pbr.open(path)
        table = before.read('tables/main.csv')
        before.close()
        results.rewrite(path, path, title='Renamed', add_view={'name': 'All', 'mode': 'time', 'signals': ['x'],
                                                               'x': [0, 1]})
        r = results.load(path)
        self.assertEqual(r.title, 'Renamed')
        self.assertEqual(r.views[0]['x'], [0.0, 1.0])
        with pbr.open(path) as c:
            self.assertEqual(c.read('tables/main.csv'), table)
            self.assertIn('x = [0.0, 1.0]\n', c.text('manifest.toml'))

    def test_a_change_leaves_a_mark(self):
        path = self.path('run.pbr')
        results.save(path, {'t': [0.0, 1.0], 'x': [1.0, 2.0]}, MANIFEST, title='Run')
        r = results.load(path)
        self.assertEqual((r.edits, r.edited, r.manifest['version']), ([], False, '1.0'))
        view = {'name': 'All', 'mode': 'time', 'signals': ['x']}

        results.rewrite(path, path, title='Renamed', note='a better name')
        results.rewrite(path, path, add_view=view, title='Again', app_version='2')
        r = results.load(path)
        self.assertEqual((r.title, r.views, r.edited, r.unknown), ('Again', [view], False, []))
        self.assertEqual(r.manifest['version'], '1.1')
        [mark] = r.edits  # changes in a row by one app and one person are one mark, which keeps the oldest values
        self.assertEqual({k: mark[k] for k in ('app', 'app_version', 'what', 'summary', 'note', 'undo', 'undoable')},
                         {'app': 'script', 'app_version': '2', 'what': 'meta', 'summary': 'Changed title, views',
                          'note': 'a better name', 'undo': 'edits/1.ndjson', 'undoable': True})
        self.assertRegex(mark['by'], '^(unknown|[^@]+@[^@]+)$')
        self.assertRegex(mark['via'], self.VIA)
        self.assertLess(abs(datetime.datetime.now(datetime.timezone.utc) - mark['at']), datetime.timedelta(minutes=5))
        with pbr.open(path) as c:
            self.assertEqual(c.text('edits/1/manifest.toml'), 'absent = ["results.view"]\ntitle = "Run"\n')

        results.rewrite(path, path, views=[], description='', app='julix')  # another app's is a mark of its own
        r = results.load(path)
        self.assertEqual((r.views, 'view' in r.manifest['results']), ([], False))
        self.assertEqual([(m['n'], m['app'], m['summary']) for m in r.edits],
                         [(1, 'script', 'Changed title, views'), (2, 'julix', 'Changed views')])
        self.assertEqual(set(r.check().values()), {'ok'})

        with open(path, 'rb') as f:
            before = f.read()
        results.rewrite(path, path, title='Again', description='', views=[])  # nothing changes: nothing is written
        with open(path, 'rb') as f:
            self.assertEqual(f.read(), before)
        results.rewrite(path, self.path('copy.pbr'), title='Again')
        self.assertEqual(len(results.load(self.path('copy.pbr')).edits), 2)

        w = results.ResultsWriter(self.path('live.pbr'), MANIFEST)
        with self.assertRaisesRegex(pbr.PbrError, 'still being written'):
            results.rewrite(self.path('.live.pbr.writing'), self.path('b.pbr'), title='x')
        w.abort()

    def test_which_marks_count(self):
        def marks(*edits):
            found = pbr.marks({'edit': [dict(e, undo='u') if e.get('what') != 'subset' else e for e in edits]})
            return [(m['in_force'], m['undoable']) for m in found], pbr.edited(found)

        data, meta, subset = {'what': 'data'}, {'what': 'meta'}, {'what': 'subset'}

        def undo(n):
            return {'what': 'undo', 'undoes': n}

        self.assertEqual(marks(), ([], False))
        self.assertEqual(marks(data), ([(True, True)], True))
        self.assertEqual(marks(subset), ([(True, False)], True))
        self.assertEqual(marks({'what': 'something newer'}), ([(True, True)], True))
        self.assertEqual(marks(data, meta), ([(True, False), (True, True)], True))
        self.assertEqual(marks(data, undo(1)), ([(False, False), (True, True)], False))
        self.assertEqual(marks(data, undo(1), undo(2)), ([(True, True), (False, False), (True, True)], True))
        self.assertEqual(marks(meta, data, undo(2)), ([(True, True), (False, False), (True, True)], False))
        self.assertEqual(pbr.marks({'edit': 'x'}), [])

    def test_a_manifest_is_toml_1_0(self):
        good = 'a = "\\\\e 10:30 {" # 10:30 \\e {\nb = { c = [1,\n2,], d = \'\\e\' }\nt = 2026-01-01T10:30:00+01:00\nu = 10:30:00\n'
        self.assertEqual(pbr.parse_manifest(good.encode())['b'], {'c': [1, 2], 'd': '\\e'})
        for bad in ('t = 2026-01-01T10:30Z\n', 't = 10:30\n', 'a = "\\e"\n', 'a = """\\x41"""\n', 'b = { c = 1, }\n',
                    'b = {\nc = 1 }\n', 'b = { c = [{ d = 1 }],\ne = 1 }\n'):
            with self.subTest(bad), self.assertRaises(ValueError):
                pbr.parse_manifest(bad.encode())

    def test_a_long_log(self):
        def written(lines):
            path, most = self.path(f'{lines}.pbr'), 0
            w = results.ResultsWriter(path, MANIFEST)
            for i in range(0, lines, 700):
                w.log([{'wall': f'2026-12-09T14:42:{10 + n // 1000}Z', 'level': 'info', 'text': f'line {n}'}
                       for n in range(i, min(lines, i + 700))])
                with open(self.path(f'.{lines}.pbr.writing/log.csv')) as f:
                    most = max(most, sum(1 for _ in f))
            w.close()
            self.assertLessEqual(most, 1 + 10_000 + 2_001)
            return results.load(path).log

        whole = written(11_000)
        self.assertEqual((len(whole), whole[10_000]['text']), (11_000, 'line 10000'))
        cut = written(14_500)
        self.assertEqual(len(cut), 11_001)
        self.assertEqual(cut[10_000], {'wall': '2026-12-09T14:42:20Z', 't': None, 'level': 'info', 'source': 'log',
                                       'text': '3500 lines left out'})
        self.assertEqual([cut[i]['text'] for i in (9_999, 10_001, -1)], ['line 9999', 'line 13500', 'line 14499'])

    def test_secrets_are_left_out(self):
        # made of pieces, so that no scanner takes this file for a leak; the cases of the C++ library (tests/pbr_test.cpp)
        token, model = 'ghp_' + 'Example0Example0Example0', 'sk-' + 'proj-Example0Example0Example0'
        begin, end = '-----BEGIN ' + 'PRIVATE KEY-----', '-----END ' + 'PRIVATE KEY-----'
        body = 'MIIEvQIBADANBgkqhkiG9w0BAQEFAASC'
        kept = ['a task-scheduler-of-the-controller-model ran', 'token=3 of 8', 'if password == nil', 'Bearer of news',
                'see https://example.org:8080/a@b', 'secret=false', 'é = "password"',
                'the npm_config_registry_and_some_other_long_setting_name is set', 'class sk-spinner-wave-rect-1-animation']
        removed = {f'cloning with {token} now': 'cloning with [removed] now',
                   'PGPASSWORD="two words" psql': 'PGPASSWORD="[removed]" psql',
                   'git clone https://someone:letmein@example.org/x.git':
                       'git clone https://someone:[removed]@example.org/x.git',
                   'Authorization: Bearer abcdefghij0123456789.xyz': 'Authorization: Bearer [removed]'}

        def said(second, text):
            return {'wall': f'2026-12-09T14:42:1{second}Z', 'level': 'info', 'source': 'script', 'text': text}

        path = self.path('a.pbr')
        w = results.ResultsWriter(path, dict(MANIFEST, results={
            'solver': {'name': 'Dopri5', 'options': 'password=hunter2 verbose'}}))
        w.log([said(0, t) for t in kept] + [said(1, t) for t in removed]
              + [said(3, begin), said(3, body), said(3, "another block's output, in between")])
        w.log([said(4, body), said(4, end), said(4, 'after the key')])  # the key goes on into the next batch
        w.parameters([{'kind': 'setting', 'name': 'llm.api_key', 'value': 'anything at all'},
                      {'kind': 'setting', 'name': 'note', 'value': 'use ' + model}])
        w.parameters([{'kind': 'variable', 'name': 'k', 'value': 2.0}])
        w.source('models/run.py', f'KEY = "{token}"\n', role='script')
        w.source('models/clean.py', 'password = input()\n')
        w.close('folder')

        for base, _, names in os.walk(path):
            for name in names:
                with open(os.path.join(base, name), encoding='utf-8') as f:
                    text = f.read()
                for secret in (token, model, body, 'two words', 'letmein', 'hunter2', 'abcdefghij0123456789',
                               'anything at all'):
                    self.assertNotIn(secret, text, name)
        r = results.load(path)
        self.assertEqual([e['text'] for e in r.log],
                         kept + list(removed.values())
                         + ['[removed]', '[removed]', "another block's output, in between", '[removed]', '[removed]',
                            'after the key', 'models/run.py not copied: it holds what looks like a secret',
                            '8 secrets removed'])  # the solver's, five in the log, two parameters
        self.assertEqual((r.log[-1]['wall'], r.log[-1]['source']), ('2026-12-09T14:42:11Z', 'log'))
        self.assertEqual([p['value'] for p in r.parameters], ['[removed]', 'use [removed]', '2'])
        self.assertEqual(r.solver['options'], 'password=[removed] verbose')
        self.assertEqual([s.get('copied') for s in r.sources], [None, 'sources/models/clean.py'])

    def test_a_large_table_is_zipped_for_speed(self):
        value = random.Random(7)
        values = [f',{value.randrange(10**6)},{value.randrange(10**6)}\n' for _ in range(600)]

        def table(size):  # values that come again far apart: the default level finds them, level 1 few
            text = 't,x,y\n'
            while len(text) < size:
                text += ''.join(f'{i}{value.choice(values)}' for i in range(10_000))
            return text.encode()

        def packed(data, level):  # what a level makes of some bytes, as an entry holds them
            z = zlib.compressobj(level, zlib.DEFLATED, -15)
            return len(z.compress(data) + z.flush())

        large, small = table(5 << 20), table(1 << 20)
        parts = {'manifest.toml': b'format = "paperboat"\n', 'tables/large.csv': large, 'tables/small.csv': small,
                 'sources/large.txt': large}
        for name, data in parts.items():
            os.makedirs(os.path.dirname(self.path('folder/' + name)), exist_ok=True)
            with open(self.path('folder/' + name), 'wb') as f:
                f.write(data)
        pbr.zip_folder(self.path('folder'), self.path('a.pbr'))
        with zipfile.ZipFile(self.path('a.pbr')) as z:
            sizes = {e.filename: e.compress_size for e in z.infolist()}
            self.assertEqual(z.read('tables/large.csv'), large)
        self.assertGreater(packed(large, 1), packed(large, -1) * 1.05)  # the data tells the two levels apart
        self.assertEqual(sizes['tables/large.csv'], packed(large, 1))
        self.assertEqual(sizes['tables/small.csv'], packed(small, -1))
        self.assertEqual(sizes['sources/large.txt'], packed(large, -1))

    def test_a_value_removed_for_its_name_is_followed(self):
        key, path = 'k3y-' + '7f2a9c1e4b', self.path('a.pbr')
        w = results.ResultsWriter(path, {'results': {'table': [{'id': 'main', 'kind': 'changes'}], 'signal': [
            {'id': i, 'table': 'main', 'type': 'text'} for i in ('state', 'api_token')]}})
        # a cell looked at before the value was known is looked at again, though it is the same
        w.table('main', {'t': [0.0, 1.0, 2.0], 'state': [f'x {key}'] * 3, 'api_token': ['letters-only', key, key]})
        w.close()
        with pbr.Container(path) as c:
            self.assertEqual(c.read('tables/main.csv').decode().split('\n'),
                             ['t,state,api_token', f'0,x {key},[removed]', f'1,x {key},[removed]',
                              '2,x [removed],[removed]', ''])

        followed = _secrets.Followed()
        for value in [f'tok-{i:04d}-abc' for i in range(40)] + ['abc12345', 'abc12345xyz', 'letters-only', '12345678',
                                                                 'a1b2c3']:
            followed.note(value)
        self.assertEqual(followed.count, 42)  # from 8 characters, with a letter and a digit
        self.assertEqual(followed.take(b'x abc12345xyz abc12345 tok-0031-abc letters-only 12345678 a1b2c3'),
                         (b'x [removed] [removed] [removed] letters-only 12345678 a1b2c3', 3))  # the longest first

    def test_events_that_name_a_signal_after_some_that_do_not(self):
        path = self.path('a.pbr')
        w = results.ResultsWriter(path, MANIFEST)
        w.table('main', {'t': [0.0], 'x': [2.0]})
        w.events([{'t': 0.0, 'kind': 'mode', 'name': 'a, b'}])
        w.events([{'t': 0.5, 'kind': 'when', 'name': 'step', 'signal': 'x'}])
        w.events([{'t': 1.0, 'kind': 'stop', 'name': 'stop'}])
        w.close()
        r = results.load(path)
        self.assertEqual(r.manifest['kind_version'], '1.1')
        self.assertEqual([(e['name'], e['signal']) for e in r.events], [('a, b', None), ('step', 'x'), ('stop', None)])

    def test_rewrite_a_folder_in_place(self):
        path = self.path('run.pbr')
        results.save(path, {'t': [0.0], 'x': [1.0]}, MANIFEST, form='folder')
        results.rewrite(path, path, title='Again', form='folder')
        self.assertEqual(results.load(path).title, 'Again')
        self.assertEqual(os.listdir(self.tmp), ['run.pbr'])

    def test_20_000_variables_and_a_manifest_too_large(self):
        def run(about):
            ids = [f'body.joint{i}.phi' for i in range(20_000)]  # no signal is t: the service refuses one
            return ids, dict(MANIFEST, results={'table': [{'id': 'main', 'kind': 'variable'}], 'signal': [
                {'id': i, 'table': 'main', 'description': about} for i in ids]})

        ids, manifest = run('Absolute rotation angle of the joint')
        w = results.ResultsWriter(self.path('a.pbr'), manifest)
        w.table('main', {i: [1.0] for i in ['t'] + ids})
        w.close()
        with pbr.Container(self.path('a.pbr')) as c:
            self.assertGreater(len(c.read('manifest.toml')), 1 << 20)
            self.assertEqual(len(c.manifest['results']['signal']), 20_000)

        # one too large is refused as it is made; the pbr service hears of the signals as their table begins, so there then
        large = None
        with self.assertRaisesRegex(pbr.PbrError, r'these 20000 variables is \d+ MiB, over the 16 MiB .* like them fit'):
            large = results.ResultsWriter(self.path('b.pbr'), run('a' * 1000)[1])
            large.table('main', {i: [1.0] for i in ['t'] + ids})
        if large:
            large.abort()
        self.assertEqual(os.listdir(self.tmp), ['a.pbr'])  # no folder stays in the next write's way

    def test_sources(self):
        path = self.path('run.pbr')
        w = results.ResultsWriter(path, dict(MANIFEST), copy_limit=10)
        w.source('model.py', 'print(1)\n', role='script')
        w.source('big.py', 'x' * 20, role='data')
        w.source('module.wasm', b'\x00asm\xff', role='data')
        w.table('main', {'t': [0.0], 'x': [1.0]})
        w.close()
        r = results.load(path)
        self.assertEqual([s.get('copied') for s in r.sources], ['sources/model.py', None, None])
        self.assertEqual(r.primary_source['path'], 'model.py')
        self.assertEqual(sorted(r.check()), ['sources/model.py', 'tables/main.csv'])

    def test_manifest_corners(self):
        m = {'format': 'paperboat', 'kind': 'x', 'version': '1.0', 'kind_version': '1.0', 'state': 'complete',
             'created': datetime.datetime(2026, 12, 9, 14, 42, 8, 250000, tzinfo=datetime.timezone.utc),
             'description': 'a "q"\\\t\x01\x7f',
             'extensions': {'my.app': {'n': {'deep': [1, 2]}}},
             'x': {'only': {'a': 1}, 'empty': {}},
             'zz': 1e21, 'neg': -0.0, 'whole': 5.0, 'inf': math.inf}
        self.assertEqual(pbr.dump_manifest(m), '''format = "paperboat"
kind = "x"
version = "1.0"
kind_version = "1.0"
state = "complete"
created = 2026-12-09T14:42:08.250Z
description = "a \\"q\\"\\\\\\t\\u0001\\u007F"
zz = 1e+21
neg = -0.0
whole = 5.0
inf = inf

[x.only]
a = 1

[x.empty]

[extensions."my.app"]
n = { deep = [1, 2] }
''')
        with self.assertRaises(pbr.PbrError):
            pbr.dump_manifest({'kind': 'x', 'n': 1 << 64})

    def test_event_generators(self):
        rows = [{'t': 0.0, 'kind': 'mode', 'name': 'start'},
                {'t': 0.5, 'kind': 'when', 'name': 'step', 'signal': 'x'},
                {'t': 1.0, 'kind': 'stop', 'name': 'stop'}]
        for events, version in [(rows, '1.1'), (rows[:1], '1.0'), ([], '1.0')]:
            with self.subTest(events=events):
                path = self.path(f'events-{len(events)}.pbr')
                results.save(path, {'t': [0.0, 1.0], 'x': [1.0, 2.0]}, MANIFEST, events=(e for e in events))
                r = results.load(path)
                self.assertEqual(r.manifest['kind_version'], version)
                defaults = {'value': None, 'note': None}
                if version == '1.1':
                    defaults['signal'] = None
                self.assertEqual(r.events, [defaults | e for e in events])
                with pbr.open(path) as container:
                    header = b't,kind,name,value,note' + (b',signal' if version == '1.1' else b'')
                    self.assertEqual(container.read('events.csv').splitlines()[0], header)

        def reused_row():
            row = {}
            for event in rows:
                row.clear()
                row.update(event)
                yield row

        path = self.path('reused.pbr')
        results.save(path, {'t': [0.0, 1.0], 'x': [1.0, 2.0]}, MANIFEST, events=reused_row())
        self.assertEqual([e['name'] for e in results.load(path).events], ['start', 'step', 'stop'])

    def test_version_while_writing(self):
        path = self.path('events.pbr')
        writer = results.ResultsWriter(path, MANIFEST)
        writer.table('main', {'t': [0.0], 'x': [2.0]})
        writer.events(iter([{'t': 0.0, 'kind': 'mode', 'name': 'start', 'signal': 'x'}]))
        with pbr.open(self.path('.events.pbr.writing')) as container:
            self.assertEqual(container.kind_version, '1.1')
        writer.close()

        writer = results.ResultsWriter(path, dict(MANIFEST, kind_version='1.0'))
        writer.table('main', {'t': [0.0], 'x': [2.0]})
        writer.manifest['results']['signal'][0]['start_date'] = MANIFEST['created']
        try:
            with self.assertRaisesRegex(pbr.PbrError, 'kind_version'):
                writer.close()
        finally:
            writer.abort()

    def test_explicit_results_version(self):
        m = dict(MANIFEST, kind_version='1.0')
        for attrs in [{'shape': [1], 'labels': ['a']}, {'start_date': MANIFEST['created']}]:
            with self.subTest(attrs=attrs), self.assertRaisesRegex(pbr.PbrError, 'kind_version'):
                results.ResultsWriter(self.path('bad.pbr'), dict(m, results={
                    'signal': [dict(attrs, id='x', table='main')]}))
        path = self.path('events.pbr')
        tables = {'t': [0.0], 'x': [2.0]}
        event = {'t': 0.0, 'kind': 'mode', 'name': 'start', 'signal': 'x'}
        with self.assertRaisesRegex(pbr.PbrError, 'kind_version'):
            results.save(path, tables, m, events=iter([event]))
        self.assertFalse(os.path.exists(path))
        results.save(path, tables, m, events=iter([]))
        self.assertEqual(results.load(path).manifest['kind_version'], '1.0')
        results.save(path, tables, dict(m, kind_version='1.1'), events=iter([event]))
        self.assertEqual(results.load(path).events, [dict(event, value=None, note=None)])

    def test_results_1_1_series(self):
        plain = self.path('plain.pbr')
        results.save(plain, {'t': [0.0, 1.0], 'x': [1.0, 2.0]}, MANIFEST,
                     events=[{'t': 0.5, 'kind': 'mode', 'name': 'a'}])
        r0 = results.load(plain)
        self.assertEqual(r0.manifest['kind_version'], '1.0')
        self.assertEqual(r0.events, [{'t': 0.5, 'kind': 'mode', 'name': 'a', 'value': None, 'note': None}])

        series_path = self.path('series.pbr')
        m = dict(MANIFEST, results={
            'table': [{'id': 'main', 'kind': 'fixed', 'dt': 0.5}],
            'signal': [
                {'id': 'pos', 'table': 'main', 'unit': 'm', 'shape': [2], 'labels': ['x', 'y']},
                {'id': 'temp', 'table': 'main', 'unit': 'K',
                 'start_date': datetime.datetime(2026, 12, 14, 9, 0, 0, tzinfo=datetime.timezone.utc)},
            ],
        })
        results.save(series_path, {'t': [0.0, 0.5], 'pos[1]': [0.0, 1.0], 'pos[2]': [2.0, 3.0], 'temp': [293.15, 294.5]},
                     m, events=[
                         {'t': 0.5, 'kind': 'crossing', 'name': 'peak', 'signal': 'temp'},
                         {'t': 1.0, 'kind': 'stop', 'name': 'stop', 'signal': None},
                     ])
        r1 = results.load(series_path)
        self.assertEqual(r1.manifest['kind_version'], '1.1')
        self.assertEqual(r1.unknown, [])
        self.assertEqual(r1.signals['pos']['labels'], ['x', 'y'])
        self.assertEqual(r1.signals['temp']['start_date'],
                         datetime.datetime(2026, 12, 14, 9, 0, 0, tzinfo=datetime.timezone.utc))
        self.assertEqual(r1.events, [
            {'t': 0.5, 'kind': 'crossing', 'name': 'peak', 'value': None, 'note': None, 'signal': 'temp'},
            {'t': 1.0, 'kind': 'stop', 'name': 'stop', 'value': None, 'note': None, 'signal': None},
        ])

    def test_to_pandas(self):
        try:
            import pandas  # noqa: F401
        except ImportError:
            self.skipTest('no pandas')
        path = self.path('run.pbr')
        results.save(path, {'t': [0.0, 1.0], 'x': [1.0, 2.0]}, MANIFEST)
        df = results.load(path).to_pandas()
        self.assertEqual(list(df['x']), [1.0, 2.0])
        self.assertEqual(list(df.index), [0.0, 1.0])


if __name__ == '__main__':
    unittest.main()
