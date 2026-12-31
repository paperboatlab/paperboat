"""paperboat.pbr and paperboat.results against the conformance fixtures (docs/pbr/conformance/README.md): every
read/ case reads to its expected values (each double by its bits), every write/ case writes each part's exact bytes.

    python3 -m unittest discover -s tests/python

They are the copy in tests/pbr, the fixtures at the paperboat commit in tests/pbr/PIN (CI checks the copy is that
commit's: scripts/pbr-fixtures.py pin-check tests/pbr); PBR_FIXTURES names another, docs/pbr/conformance for one.
"""

import base64
import datetime
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
from unittest import mock

import own_folders  # noqa: F401  a run's own folders, never the person's
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'runtimes', 'python', 'lib'))

from paperboat import pbr, results  # noqa: E402

FIXTURES = os.environ.get('PBR_FIXTURES') or os.path.join(HERE, '..', 'pbr')


def bits(x):
    return struct.pack('>d', x).hex()


def double(b):
    return struct.unpack('>d', bytes.fromhex(b))[0]


def as_json(v):
    """A manifest's TOML values in the fixtures' JSON form: a double as its bits, a date and time as its text."""
    if isinstance(v, dict):
        return {k: as_json(x) for k, x in v.items()}
    if isinstance(v, list):
        return [as_json(x) for x in v]
    if isinstance(v, float):
        return {'f64': bits(v)}
    if isinstance(v, datetime.datetime):
        return {'datetime': pbr.format_time(v)}
    return v


def from_json(v):
    """The fixtures' JSON form to the values a caller gives."""
    if isinstance(v, dict):
        if set(v) == {'f64'}:
            return double(v['f64'])
        if set(v) == {'datetime'}:
            return datetime.datetime.fromisoformat(v['datetime'].replace('Z', '+00:00'))
        return {k: from_json(x) for k, x in v.items()}
    if isinstance(v, list):
        return [from_json(x) for x in v]
    return v


def cell_json(v):
    """A decoded cell in the fixtures' form: a double as its bits, an i64 as its digits."""
    if isinstance(v, float):
        return bits(v)
    if isinstance(v, int) and not isinstance(v, bool):
        return str(v)
    return v


def same_cells(test, got, want, where):
    test.assertEqual(len(got), len(want), where)
    for i, (g, w) in enumerate(zip(got, want)):
        if isinstance(g, float) and math.isnan(g):  # a NaN read compares equal to any NaN
            test.assertTrue(w is not None and math.isnan(double(w)), f'{where}[{i}]: NaN, expected {w}')
        else:
            test.assertEqual(cell_json(g), w, f'{where}[{i}]')


def read_json(path):
    with open(path, encoding='utf-8') as f:
        return json.load(f)


def files_of(folder):
    found = {}
    for base, dirs, names in os.walk(folder):
        for n in names:
            p = os.path.join(base, n)
            with open(p, 'rb') as f:
                found[os.path.relpath(p, folder).replace(os.sep, '/')] = f.read()
    return found


def cases(kind):
    root = os.path.join(FIXTURES, kind)
    for group in sorted(os.listdir(root)):
        base = os.path.join(root, group)
        if os.path.exists(os.path.join(base, 'input.json')) or os.path.exists(os.path.join(base, 'expected.json')):
            yield group, base
            continue
        for case in sorted(os.listdir(base)):
            yield f'{group}/{case}', os.path.join(base, case)


class Numbers(unittest.TestCase):
    def test_numbers_csv(self):
        with open(os.path.join(FIXTURES, 'numbers.csv'), encoding='utf-8', newline='') as f:
            rows = list(pbr.iter_csv(f))
        self.assertEqual(rows[0], ['bits', 'hex', 'text', 'use', 'note'])
        for b, _, text, use, note in rows[1:]:
            with self.subTest(text=text, use=use, note=note):
                if use == 'refuse':
                    with self.assertRaises(pbr.PbrError):
                        pbr.parse_double(text if text is not None else None)
                    continue
                got = pbr.parse_double(text)
                if math.isnan(double(b)):
                    self.assertTrue(math.isnan(got))
                else:
                    self.assertEqual(bits(got), b)
                if use == 'both':
                    self.assertEqual(pbr.format_double(double(b)), text)


class Read(unittest.TestCase):
    def test_read_cases(self):
        n = 0
        for name, case in cases('read'):
            expected = read_json(os.path.join(case, 'expected.json'))
            for form in expected['forms']:
                path = os.path.join(case, 'folder' if form == 'folder' else 'file.pbr')
                with self.subTest(case=name, form=form):
                    self.check_read(path, expected)
                    n += 1
        self.assertGreater(n, 40)

    def check_read(self, path, expected):
        if expected['opens'] is False:
            with self.assertRaises(pbr.Refused) as e:
                pbr.open(path).close()
            self.assertEqual(e.exception.reason, expected['refusal'], str(e.exception))
            if 'needs' in expected:
                self.assertEqual(e.exception.needs, expected['needs'])
            return
        with pbr.open(path) as c:
            self.assertEqual(c.opens, expected['opens'])
            self.assertEqual(c.state, expected['state'])
            self.assertEqual(as_json(c.manifest), expected['manifest'])
            self.assertEqual({p: {'listed': part.listed, 'hash': c.check(p)} for p, part in c.parts.items()},
                             expected['parts'])
            self.assertEqual(sorted(c.unknown), sorted(expected['unknown']))
            self.assertEqual(c.stopped, expected.get('stopped', False))
            self.assertEqual([{k: m.get(k) for k in ('n', 'what', 'in_force', 'undoable')} for m in c.edits],
                             expected.get('edits', []))
            self.assertEqual(c.edited, expected.get('edited', False))
        if expected['opens'] != 'kind':
            with self.assertRaises(pbr.PbrError):
                results.open(path)
            return
        r = results.load(path)
        self.assertEqual(sorted(r.unknown), sorted(expected['unknown']))
        self.assertEqual(r.stopped, expected.get('stopped', False))
        for table_id, columns in expected.get('tables', {}).items():
            got = r.columns(table_id)
            self.assertEqual(list(got), list(columns), f'table {table_id}: its columns')
            for col, want in columns.items():
                same_cells(self, got[col], want, f'{table_id}/{col}')
        for part in ('events', 'parameters', 'log'):
            want = expected.get(part, [])
            got = [{k: (bits(v) if isinstance(v, float) else v) for k, v in row.items()} for row in getattr(r, part)]
            self.assertEqual(got, want, part)
        for signal_id, s in r.signals.items():  # every signal reads as a series of its table's rows
            self.assertEqual(len(r[signal_id]), len(r.columns(s['table'])['t']))


# What only the service and the C++ library make (docs/pbr/api.md 2.4): a change of the data, its undo, a subset.
NOT_WRITTEN = {'edit-data', 'edit-twice', 'edit-whole', 'subset', 'undo', 'undo-whole'}


class Write(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix='pbr-test-')

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def test_write_cases(self):
        n = 0
        for name, case in cases('write'):
            if name in NOT_WRITTEN:
                continue
            with self.subTest(case=name):
                want = files_of(os.path.join(case, 'folder'))
                for form in ('folder', 'zip'):
                    out = os.path.join(self.tmp, f'{name}-{form}.pbr')
                    self.write(case, out, form)
                    if form == 'folder':
                        got = files_of(out)
                        self.assertEqual(sorted(got), sorted(want), 'the parts written')
                        for p in want:
                            self.assertEqual(got[p].decode('utf-8', 'replace'), want[p].decode('utf-8', 'replace'), p)
                            self.assertEqual(got[p], want[p], p)
                    else:
                        self.check_zip(out, want)
                    self.assertFalse([f for f in os.listdir(self.tmp) if f.startswith('.')], 'nothing left beside')
                n += 1
        self.assertGreaterEqual(n, 12)

    def check_zip(self, path, want):
        with pbr.open(path) as c:
            self.assertEqual(sorted(c.parts), sorted(p for p in want if p != 'manifest.toml'))
            self.assertEqual(c.read('manifest.toml'), want['manifest.toml'])
            for p in c.parts:
                self.assertEqual(c.read(p), want[p], p)
                self.assertEqual(c.check(p), 'ok', p)
        with zipfile.ZipFile(path) as z:
            infos = sorted(z.infolist(), key=lambda i: i.header_offset)
        self.assertEqual((infos[0].filename, infos[0].compress_type), ('manifest.toml', 0))
        for info in infos:
            self.assertEqual((info.date_time, info.flag_bits & 0x800), ((1980, 1, 1, 0, 0, 0), 0x800), info.filename)
        if shutil.which('unzip'):
            subprocess.run(['unzip', '-tq', path], check=True, capture_output=True)

    def write(self, case, out, form):
        given = read_json(os.path.join(case, 'input.json'))
        source = os.path.join(case, 'source' if form == 'folder' else 'source.pbr')
        if 'patch' in given:  # a change that leaves a mark
            with mock.patch.object(pbr, 'stamp', lambda: from_json(given['writer'])):
                results.rewrite(source, out, form=form, **from_json(given['patch']))
            return
        if os.path.exists(source):  # a rewrite that leaves none
            def edit(m):
                m['title'] = given['title']
                m['results'].setdefault('view', []).append(from_json(given['add_view']))

            pbr.rewrite(source, out, edit=edit, form=form)
            return
        manifest = from_json(given['manifest'])
        if 'parts' in given:  # a container writer
            w = pbr.Writer(out, manifest)
            for p in given['parts']:
                data = base64.b64decode(p['base64']) if 'base64' in p else p['text']
                w.add(p['path'], data, type=p['type'], role=p.get('role'), **p.get('extra', {}))
            w.close(form)
            return
        w = results.ResultsWriter(out, manifest)
        for s in given.get('sources', []):
            w.source(s['path'], s['text'], copied=s.get('copied'))
        types = {}
        for s in manifest['results']['signal']:
            types.update((e, s.get('type', 'f64')) for e in results.element_ids(s))
        for table_id, columns in given.get('tables', {}).items():
            w.table(table_id, {c: [self.value(v, 'f64' if c == 't' else types[c]) for v in vs]
                               for c, vs in columns.items()})
        if 'events' in given:
            w.events([dict(e, t=double(e['t'])) for e in given['events']])
        if 'parameters' in given:
            w.parameters(given['parameters'])
        if 'log' in given:
            w.log([dict(e, t=None if e['t'] is None else double(e['t'])) for e in given['log']])
        w.close(form)

    @staticmethod
    def value(v, type_):
        if v is None:
            return None
        if type_ == 'f64':
            return double(v)
        if type_ == 'i64':
            return int(v)
        return v


if __name__ == '__main__':
    unittest.main()
