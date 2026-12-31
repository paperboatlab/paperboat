"""The Python library in a session: every fixture and every test of the library alone (test_conformance.py,
test_library.py) again through the session's socket to the pbr service (docs/pbr/api.md 1.1), then what only a session
has: the same script's file in one and alone, a folder that is only read, an app's own folder, a service that goes.

    PBR_BIN=build scripts/sandbox.sh -- python3 -m unittest discover -s tests/python -p test_service.py

The session is a lease of a paperboatd of the test's own. Without PBR_BIN they are skipped.
"""

import datetime
import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

import own_folders  # noqa: F401  a run's own folders, never the person's
import test_conformance
import test_library
from paperboat import _service, pbr, results

BIN = os.environ.get('PBR_BIN')  # sandbox.sh drops a PAPERBOAT_ name
TMP = os.path.realpath(tempfile.gettempdir())
RUNTIME = '''name = "waits"
version = "0.1.0"
protocol = "paperboat-runtime/0"
modes = ["exec"]
[native]
requires = "sh"
'''


class Session:
    """A lease on a project and a work folder of its own: `socket`, `project`, `work`."""

    def __init__(self, readonly=False):
        self.dir = tempfile.mkdtemp(prefix='s-', dir=TMP)
        self.project, self.work, home = (os.path.join(self.dir, d) for d in ('project', 'work', 'home'))
        for d in (self.project, self.work, os.path.join(home, 'runtimes'), os.path.join(self.dir, 'run')):
            os.makedirs(d)
        with open(os.path.join(home, 'runtimes', 'waits.runtime.toml'), 'w') as f:
            f.write(RUNTIME)
        control = os.path.join(self.dir, 'run', 'control.sock')
        env = {**os.environ, 'PAPERBOAT_HOME': home, 'PAPERBOAT_BACKENDS': 'native'}
        env.pop('PAPERBOAT_PBR', None)
        with open(os.path.join(self.dir, 'log'), 'wb') as log:
            self.daemon = subprocess.Popen([os.path.join(BIN, 'paperboatd'), '--socket', control, '--state',
                                            os.path.join(self.dir, 'state'), '--idle-exit', '0'],
                                           env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=log)
        self.wire = self.control = None
        try:
            self.until(lambda: os.path.exists(os.path.join(self.dir, 'run', 'pbr.sock')))
            self.control = socket.socket(socket.AF_UNIX)
            self.control.connect(control)
            self.wire = self.control.makefile('rw', encoding='utf-8')
            self.call('acquire', runtime='waits', mode='exec', project=self.project, work=self.work, readonly=readonly,
                      command=['sh', '-c', 'printf %s "$PAPERBOAT_PBR" >pbr.tmp; mv pbr.tmp pbr; exec sleep 600'])
            said = os.path.join(self.work, 'pbr')
            self.until(lambda: os.path.exists(said))
            with open(said) as f:
                self.socket = f.read()
        except BaseException:
            self.end()
            raise

    def until(self, is_so):
        for _ in range(300):
            if is_so():
                return
            time.sleep(0.05)
        with open(os.path.join(self.dir, 'log')) as f:
            raise AssertionError('paperboatd: ' + f.read())

    def call(self, op, **args):
        print(json.dumps({'id': 1, 'op': op, 'args': args}), file=self.wire, flush=True)
        for line in self.wire:
            said = json.loads(line)
            if said.get('id') == 1:
                if not said['ok']:
                    raise AssertionError(said['error'])
                return said['result']
        raise AssertionError('paperboatd went away')

    def kill_service(self):
        """The service without an end of its own; paperboatd starts another."""
        for pid in subprocess.run(['pgrep', '-P', str(self.daemon.pid), '-f', 'paperboat-pbr'], check=True,
                                  capture_output=True, text=True).stdout.split():
            os.kill(int(pid), signal.SIGKILL)

    def end(self):
        for f in (self.wire, self.control):
            if f:
                f.close()
        self.daemon.terminate()
        self.daemon.wait(30)
        shutil.rmtree(self.dir, ignore_errors=True)


@unittest.skipUnless(BIN, 'PBR_BIN names no build of paperboatd')
class InSession(unittest.TestCase):
    readonly = False

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.session = Session(cls.readonly)
        cls.addClassCleanup(cls.session.end)
        cls.asked = asked = []
        ask = _service.File.ask

        def heard(file, method, route, *args, **kwargs):
            asked.append(f'{method} {route}')
            return ask(file, method, route, *args, **kwargs)

        tmp = os.path.join(cls.session.project, 'tmp')
        if not cls.readonly:
            os.mkdir(tmp)
        for patch in (mock.patch.dict(os.environ, {'PAPERBOAT_PBR': cls.session.socket}),
                      mock.patch.object(tempfile, 'tempdir', tmp), mock.patch.object(_service.File, 'ask', heard)):
            patch.start()
            cls.addClassCleanup(patch.stop)

    @staticmethod
    def alone():
        env = mock.patch.dict(os.environ)
        env.start()
        del os.environ['PAPERBOAT_PBR']
        return env


class Read(InSession, test_conformance.Read):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        fixtures = os.path.join(cls.session.project, 'fixtures')
        shutil.copytree(os.path.join(test_conformance.FIXTURES, 'read'), os.path.join(fixtures, 'read'))
        for base, dirs, _ in list(os.walk(fixtures)):
            if 'folder' in dirs:  # the service's files have the ending
                os.rename(os.path.join(base, 'folder'), os.path.join(base, 'folder.pbr'))
                os.symlink('folder.pbr', os.path.join(base, 'folder'))
        patch = mock.patch.object(test_conformance, 'FIXTURES', fixtures)
        patch.start()
        cls.addClassCleanup(patch.stop)

    def test_read_cases(self):
        super().test_read_cases()
        self.assertGreater(self.asked.count('GET part'), 100)


class Write(InSession, test_conformance.Write):
    def test_write_cases(self):
        super().test_write_cases()
        finished = [a for a in self.asked if a.endswith('/finish')]
        self.assertGreaterEqual(len(finished), 7)


class Library(InSession, test_library.Library):
    VIA = r'^paperboatd \d'


SCRIPT = '''import math, sys
from datetime import datetime, timezone
from paperboat import pbr, results

path, started = sys.argv[1], datetime(2026, 12, 9, 14, 42, 9, 250000, timezone.utc)
w = results.ResultsWriter(path, {
    'title': 'A pendulum, twice', 'created': started, 'origin': {'app': 'script', 'app_version': '2'},
    'results': {'signal': [
        {'id': 'q', 'name': 'Angle', 'table': 'main', 'unit': 'rad'}, {'id': 'n', 'table': 'main', 'type': 'i64'},
        {'id': 'on', 'table': 'main', 'type': 'bool'}, {'id': 'said', 'table': 'main', 'type': 'text'},
        {'id': 'p', 'table': 'main', 'shape': [2]}],
        'solver': {'name': 'rk4', 'tolerance': 1e-06, 'steps': 3},
        'run': {'status': 'ok', 'started': started, 'finished': started}, 'x_mine': {'c': [0.1, 2, 'three']}}})
rows = w.open_table('main', ['t', 'n', 'q', 'on', 'p[1]', 'p[2]', 'said'])
for i in range(3000):
    rows.append([i / 100, i, math.sin(i / 100), i % 2 == 0, float('nan'), -0.0, 'a "b", c' if i else None])
w.table('late', {'t': [0.0, 1e300], 'e': [5e-324, float('-inf')]})
w.source('model.py', 'print("a model")\\n', role='model')
w.source('data.bin', bytes(range(256)))
w.source('.env', 'TOKEN=' + 'ghp' + '_' + 'a1B2' * 9 + '\\n')
w.events([{'t': 1.5, 'kind': 'state', 'name': 'on', 'value': 'yes'},
          {'t': float('inf'), 'kind': 'mark', 'name': 'end'}])
w.parameters([{'name': 'k', 'type': 'f64', 'value': 1.0}, {'name': 'n', 'value': 3},
              {'name': 'g', 'type': 'f64', 'value': '9.810'}])
w.log([{'wall': started, 't': 0.5, 'level': 'info', 'source': 'print', 'text': 'half-way, "there"'}])
w.manifest['results']['signal'].append({'id': 'never', 'table': 'after'})  # it stopped before its table
w.manifest['results']['signal'][0]['unit'] = 'deg'
w.manifest['results']['signal'].reverse()
w.close()
both = {'id': 'v1', 'name': 'Both', 'signals': ['q', 'n']}
results.rewrite(path, path, title='The pendulum', add_view=both, note='a "note"')
results.rewrite(path, path, description='Twice\\nover')
results.save(sys.argv[2], {'t': [0.0, 0.5], 'x': [1, 2]}, {'created': started, 'origin': {'app': 'script'}})
r = results.load(path)
print(r.edited, len(r.edits), r['q'].value[1].hex(), r.signals['q']['unit'], [v['id'] for v in r.manifest['results']['view']])
'''


class InOne(InSession):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix='s-')
        self.addCleanup(shutil.rmtree, self.tmp)

    def path(self, *names):
        return os.path.join(self.tmp, *names)

    def run_script(self, folder, env):
        os.mkdir(folder)
        script = os.path.join(folder, 'script.py')
        with open(script, 'w') as f:
            f.write(SCRIPT)
        lib = os.path.dirname(os.path.dirname(pbr.__file__))
        done = subprocess.run([sys.executable, script, os.path.join(folder, 'a.pbr'), os.path.join(folder, 'b.pbr')],
                              env={**env, 'PYTHONPATH': lib}, capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(sorted(os.listdir(folder)), ['a.pbr', 'b.pbr', 'script.py'])
        return done.stdout

    def test_a_script_writes_the_same_bytes_in_a_session_and_alone(self):
        without = {k: v for k, v in os.environ.items() if k != 'PAPERBOAT_PBR'}
        with tempfile.TemporaryDirectory(dir=TMP) as other:
            alone = os.path.join(other, 'alone')
            said = [self.run_script(self.path('in'), dict(os.environ)), self.run_script(alone, without)]
            self.assertEqual(*said)
            self.assertEqual(said[0].split()[:2], ['False', '1'])  # two changes in a row are one mark
            for name in ('a.pbr', 'b.pbr'):
                got = []
                for folder in (self.path('in'), alone):
                    with pbr.open(os.path.join(folder, name)) as c:
                        got.append({p: c.read(p) for p in [pbr.MANIFEST, *c.parts]})
                        marks = c.manifest.get('edit', [])
                    self.assertEqual({m['via'].split()[0] for m in marks},
                                     {'paperboatd' if folder == self.path('in') else 'python'} if marks else set())
                    text = got[-1][pbr.MANIFEST].decode()
                    for m in marks:  # when, and through whom
                        text = text.replace(f'at = {pbr.format_time(m["at"])}', 'at =').replace(m['via'], '')
                    got[-1][pbr.MANIFEST] = text
                self.assertEqual(list(got[0]), list(got[1]))
                for part in got[0]:
                    self.assertEqual(got[0][part], got[1][part], part)

    def test_a_run_is_shown_as_it_goes(self):
        w = results.ResultsWriter(self.path('live.pbr'), test_library.MANIFEST)
        rows = w.open_table('main', ['t', 'x'])
        rows.append([0.0, 1.5])
        rows.flush()
        r = results.load(self.path('.live.pbr.writing'))
        self.assertEqual((r.state, r['x'].value), ('writing', [1.5]))
        w.close()
        self.assertEqual(os.listdir(self.tmp), ['live.pbr'])
        self.assertIn('POST write', self.asked)

    def test_what_json_can_not_carry_is_written_alone(self):
        for more in ({'x_when': datetime.datetime(2026, 1, 1, tzinfo=datetime.timezone.utc)}, {'x_bound': float('inf')},
                     {'kind_version': '1.0'}, {'created': 'some day'}):
            del self.asked[:]
            results.save(self.path('a.pbr'), {'t': [0.0], 'x': [1.0]}, {**test_library.MANIFEST, **more})
            self.assertNotIn('POST write', self.asked)
            for key, v in more.items():
                self.assertEqual(results.load(self.path('a.pbr')).manifest[key], v)

    def test_a_file_elsewhere_is_the_librarys_own(self):
        with tempfile.TemporaryDirectory(dir=TMP) as other:
            del self.asked[:]
            results.save(os.path.join(other, 'a.pbr'), {'t': [0.0], 'x': [1.0]}, test_library.MANIFEST)
            self.assertEqual(results.load(os.path.join(other, 'a.pbr'))['x'].value, [1.0])
            self.assertLessEqual(set(self.asked), {'GET hello'})

    def test_a_hidden_folder_of_ones_own(self):
        os.mkdir(self.path('.cache'))
        del self.asked[:]
        for name in ('.cache/a.pbr', '.b.pbr'):
            results.save(self.path(name), {'t': [0.0], 'x': [1.0]}, test_library.MANIFEST)
            self.assertEqual(results.load(self.path(name))['x'].value, [1.0])
        self.assertLessEqual(set(self.asked), {'GET hello'})

    def test_the_work_folder(self):
        path = os.path.join(self.session.work, 'w.pbr')
        del self.asked[:]
        results.save(path, {'t': [0.0], 'x': [1.0]}, test_library.MANIFEST)
        self.assertEqual(results.load(path)['x'].value, [1.0])
        self.assertIn('POST write', self.asked)

    def test_an_apps_own_folder_is_refused(self):
        for folder in ('.malachite', '.paperboat'):
            at = os.path.join(self.session.project, folder)
            os.makedirs(at, exist_ok=True)
            self.addCleanup(shutil.rmtree, at)
            for form in ('zip', 'folder'):
                with self.assertRaisesRegex(pbr.PbrError, 'a hidden name'):
                    results.save(os.path.join(at, 'a.pbr'), {'t': [0.0], 'x': [1.0]}, test_library.MANIFEST, form=form)
            self.assertEqual(os.listdir(at), [])

    def test_a_service_that_goes(self):
        w = results.ResultsWriter(self.path('half.pbr'), test_library.MANIFEST)
        rows = w.open_table('main', ['t', 'x'])
        rows.append([0.0, 1.5])
        rows.flush()
        self.session.kill_service()
        with self.assertRaises((OSError, pbr.PbrError)):  # never a file that lacks what was written
            rows.append([1.0, 2.5])
            w.close()
        self.assertFalse(os.path.exists(self.path('half.pbr')))
        self.assertEqual(results.load(self.path('.half.pbr.writing'))['x'].value, [1.5])
        results.save(self.path('a.pbr'), {'t': [0.0], 'x': [1.0]}, test_library.MANIFEST)  # at once, by whichever
        self.assertEqual(results.load(self.path('a.pbr'))['x'].value, [1.0])

    def test_no_service_there(self):
        for there in (self.path('nobody.sock'), self.session.dir):
            with mock.patch.dict(os.environ, {'PAPERBOAT_PBR': there}):
                results.save(self.path('a.pbr'), {'t': [0.0], 'x': [1.0]}, test_library.MANIFEST)
                self.assertEqual(results.load(self.path('a.pbr'))['x'].value, [1.0])


class ReadOnly(InSession):
    readonly = True

    @unittest.skipIf(sys.platform == 'darwin', 'on a Mac a read-only session gets no results-service socket')
    def test_a_folder_that_is_only_read(self):
        path = os.path.join(self.session.project, 'kept.pbr')
        env = self.alone()
        try:
            results.save(path, {'t': [0.0], 'x': [1.0]}, test_library.MANIFEST)
        finally:
            env.stop()
        with open(path, 'rb') as f:
            was = f.read()
        self.assertEqual(results.load(path)['x'].value, [1.0])
        with self.assertRaises(PermissionError):
            results.rewrite(path, path, title='Other')
        with self.assertRaises(PermissionError):
            results.save(os.path.join(self.session.project, 'new.pbr'), {'t': [0.0], 'x': [1.0]}, test_library.MANIFEST)
        with self.assertRaises(PermissionError):
            results.save(path, {'t': [0.0], 'x': [2.0]}, test_library.MANIFEST)
        self.assertEqual(os.listdir(self.session.project), ['kept.pbr'])
        with open(path, 'rb') as f:
            self.assertEqual(f.read(), was)


del InSession  # it has no tests of its own

if __name__ == '__main__':
    unittest.main()
