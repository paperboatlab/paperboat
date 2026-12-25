"""The results kind of the Paperboat container (docs/pbr/results.md): a run's signals, events, parameters and log.

    from paperboat import results
    r = results.load("runs/motor-step.pbr")              # every table read; results.open(...) reads as asked
    r["motor.w"].t, r["motor.w"].value, r["motor.w"].unit
    r.columns("main")                                     # {"t": [...], "motor.w": [...], ...}
    r.to_pandas("main")                                   # a DataFrame indexed by t, when pandas is installed

    results.save("out.pbr", {"t": [0.0, 0.5, 1.0], "x": [1.0, 0.5, 0.25]}, units={"x": "m"})

    w = results.ResultsWriter("run.pbr", manifest)        # a run as it goes: rows appended and flushed
    rows = w.open_table("main", ["t", "x"])
    rows.append([0.0, 1.0])
    w.close()

    results.rewrite("out.pbr", "out.pbr", title="Pole-placed gain")   # the change leaves a mark, which r.edits lists

Every double is written in the container's one spelling (container.md 3.3) and read back bit for bit; what a newer
minor adds is kept on rewrite and counted in `unknown`. The standard library only (pandas only for to_pandas).

In a session ($PAPERBOAT_PBR) a file of the project is read, written and changed through the pbr service, with the same
bytes: it gives the file its mark and keeps the folder's last runs (docs/pbr/api.md).
"""

import builtins
import collections
import copy
import datetime
import hashlib
import itertools
import os
import platform
import time

from . import _secrets, _service, pbr

KIND_VERSION = '1.1'
TABLE_KINDS = {'variable', 'fixed', 'changes'}
TYPES = {'f64', 'i64', 'bool', 'text'}
PRIMARY_ROLES = {'flow', 'model', 'script', 'cell'}
EVENTS_HEADER = ['t', 'kind', 'name', 'value', 'note']
PARAMETERS_HEADER = ['kind', 'name', 'value', 'type', 'unit', 'path', 'description']
LOG_HEADER = ['wall', 't', 'level', 'source', 'text']
COPY_LIMIT = 8 << 20  # the plain-text sources copied in, in all (container.md 4.1)
LOG_FIRST, LOG_LAST = 10_000, 1_000  # the log's lines that are kept (container.md 4.5)

KEYS = {
    ('results',): ['model', 'guaranteed', 'reference', 'tolerance', 'run', 'solver', 'table', 'signal', 'view'],
    ('results', 'tolerance'): ['rtol', 'atol'],
    ('results', 'run'): ['id', 'status', 'started', 'finished', 'start', 'stop'],
    ('results', 'solver'): ['name', 'rtol', 'atol', 'dt', 'max_step'],
    ('results', 'table'): ['id', 'part', 'kind', 'unit', 'dt', 'rows'],
    ('results', 'signal'): ['id', 'table', 'name', 'unit', 'display_unit', 'path', 'description', 'type',
                            'interpolation', 'shape', 'labels', 'start_date', 'tolerance'],
    ('results', 'signal', 'tolerance'): ['rtol', 'atol'],
    ('results', 'view'): ['name', 'mode', 'signals', 'x', 'y', 'cursors', 'display_units', 'hidden'],
}

# The keys results.md gives as doubles: a whole number given for one is written as a double (container.md 2.7).
DOUBLES = {('run', 'start'), ('run', 'stop'), ('table', 'dt'), ('view', 'x'), ('view', 'cursors'), ('view', 'y'),
           ('tolerance', None), ('signal', 'tolerance'), ('solver', 'rtol'), ('solver', 'atol'), ('solver', 'dt'),
           ('solver', 'max_step')}


def element_ids(signal):
    """A signal's column ids: its id, or one per element of its shape, 1-based and row-major (pos[1], R[1,2])."""
    shape = signal.get('shape')
    if not shape:
        return [signal['id']]
    return [f'{signal["id"]}[{",".join(map(str, idx))}]' for idx in itertools.product(*(range(1, n + 1) for n in shape))]


def _items(m, key):
    v = m.get('results', {}).get(key, [])
    return v if isinstance(v, list) else []


def _unknown(c):
    """What a reader of results 1.1 doesn't know (results.md, "Newer files"): keys, table kinds, signal types and
    columns no signal names."""
    found = []
    section = c.manifest.get('results', {})
    known = KEYS[('results',)]
    found += [f'key results.{k}' for k in section if k not in known]
    if isinstance(section.get('run'), dict):
        found += [f'key results.run.{k}' for k in section['run'] if k not in KEYS[('results', 'run')]]
    for name in ('table', 'signal', 'view'):
        for i, item in enumerate(_items(c.manifest, name)):
            found += [f'key results.{name}[{i}].{k}' for k in item if k not in KEYS[('results', name)]]
    tables = _items(c.manifest, 'table')
    signals = _items(c.manifest, 'signal')
    found += [f'table {t["id"]}' for t in tables if t.get('kind') not in TABLE_KINDS]
    found += [f'signal {s["id"]}' for s in signals if s.get('type', 'f64') not in TYPES]
    for t in tables:
        if t.get('part') not in c.parts:
            continue
        named = {'t'} | {e for s in signals if s.get('table') == t['id'] for e in element_ids(s)}
        try:
            header, rows = c.csv(t['part'])
        except pbr.PbrError:
            continue  # said when the table is read
        rows.close()
        found += [f'column {t["id"]}/{h}' for h in header if h not in named]
    return found


RESULTS = pbr.Kind('results', KIND_VERSION, roles={'table', 'events', 'parameters'}, keys=KEYS, inline=['tolerance'],
                   unknown=_unknown)
pbr.register(RESULTS)


# ---- reading ----

def decode(text, type_):
    """A cell's text as its type's value: f64 a float, i64 an int, bool a bool, text a str; missing (None) is None."""
    if text is None:
        return None
    if type_ == 'f64':
        return pbr.parse_double(text)
    if type_ == 'i64':
        return pbr.parse_i64(text)
    if type_ == 'bool':
        return pbr.parse_bool(text)
    return text


class Series:
    """One signal: `t` and `value` (a tuple per row for a vector or a matrix, its elements row-major), `unit`, and
    `signal`, its manifest entry."""

    def __init__(self, signal, t, value):
        self.signal, self.t, self.value = signal, t, value
        self.id, self.unit, self.name = signal['id'], signal.get('unit'), signal.get('name')

    def __len__(self):
        return len(self.t)

    def __repr__(self):
        return f'Series({self.id!r}, {len(self)} rows, unit={self.unit!r})'


class Results:
    """A results file opened for reading. Use open() (read as asked; close it) or load() (every table read)."""

    def __init__(self, source):
        self.container = pbr.open(source)
        c = self.container
        if c.opens != 'kind' or c.kind != 'results':
            c.close()
            raise pbr.PbrError(f'{source}: a {c.kind} {c.kind_version} file, not results {KIND_VERSION}: it opens as '
                               'a container only (paperboat.pbr)')
        m = self.manifest = c.manifest
        section = m.get('results', {})
        self.title, self.description = m.get('title'), m.get('description')
        self.origin, self.environment = m.get('origin', {}), m.get('environment', {})
        self.sources, self.components, self.seeds = m.get('source', []), m.get('component', []), m.get('seed', [])
        self.run, self.solver = section.get('run', {}), section.get('solver', {})
        self.views = _items(m, 'view')
        self.tables = {t['id']: t for t in _items(m, 'table')}
        self.signals = {s['id']: s for s in _items(m, 'signal') if s.get('type', 'f64') in TYPES}
        self.state, self.stopped, self.unknown = c.state, c.stopped, c.unknown
        self.edits, self.edited = c.edits, c.edited  # the marks changes left, oldest first; whether its data was changed
        self._columns, self._cache = {}, {}

    @property
    def primary_source(self):
        """The source that decides stale (container.md 2.3): the first whose role is flow, model, script or cell."""
        return next((s for s in self.sources if s.get('role') in PRIMARY_ROLES), None)

    def _types(self, table_id):
        types = {'t': 'f64'}
        for s in self.signals.values():
            if s.get('table') == table_id:
                types.update((e, s.get('type', 'f64')) for e in element_ids(s))
        return types

    def rows(self, table_id):
        """A table's rows as they are read, each a dict of its known columns' values."""
        types = self._types(table_id)
        header, rows = self.container.csv(self.tables[table_id]['part'])
        keep = [(i, h, types[h]) for i, h in enumerate(header) if h in types]
        for n, row in enumerate(rows, 2):
            try:
                yield {h: decode(row[i], ty) for i, h, ty in keep}
            except pbr.PbrError as e:
                raise pbr.PbrError(f'{self.tables[table_id]["part"]}, row {n}: {e}') from None

    def columns(self, table_id):
        """A table's known columns, `t` and each signal's (a vector's elements by their ids), as lists."""
        if table_id not in self._columns:
            types = self._types(table_id)
            header, rows = self.container.csv(self.tables[table_id]['part'])
            rows.close()
            cols = {h: [] for h in header if h in types}
            for row in self.rows(table_id):
                for h, v in row.items():
                    cols[h].append(v)
            self._columns[table_id] = cols
        return self._columns[table_id]

    def __getitem__(self, signal_id):
        s = self.signals[signal_id]
        cols = self.columns(s['table'])
        ids = element_ids(s)
        value = cols[ids[0]] if not s.get('shape') else list(zip(*(cols[e] for e in ids)))
        return Series(s, cols['t'], value)

    def __contains__(self, signal_id):
        return signal_id in self.signals

    def _part_rows(self, path, doubles):
        if path not in self._cache:
            out = []
            if path in self.container.parts:
                header, rows = self.container.csv(path)
                for row in rows:
                    out.append({h: (pbr.parse_double(v) if h in doubles and v is not None else v)
                                for h, v in zip(header, row)})
            self._cache[path] = out
        return self._cache[path]

    @property
    def events(self):
        """events.csv's rows: t a float, the rest text (None where missing)."""
        return self._part_rows('events.csv', {'t'})

    @property
    def parameters(self):
        """parameters.csv's rows, every cell as its text: `value` is spelt as its `type` says (decode(value, type))."""
        return self._part_rows('parameters.csv', set())

    @property
    def log(self):
        """log.csv's rows: t a float or None, the rest text."""
        return self._part_rows('log.csv', {'t'})

    def check(self):
        """Every part's hash: {path: "ok" | "wrong" | "unchecked"}."""
        if 'check' not in self._cache:
            self._cache['check'] = {p: self.container.check(p) for p in self.container.parts}
        return self._cache['check']

    def to_pandas(self, table_id=None):
        """A table as a pandas DataFrame indexed by t (the first table when none is named)."""
        try:
            import pandas  # noqa: PLC0415: only to_pandas needs it
        except ImportError:
            raise ImportError('to_pandas needs pandas: add it to the Python runtime (paperboat addon add python-package pandas)') from None
        table_id = table_id or next(iter(self.tables))
        return pandas.DataFrame(self.columns(table_id)).set_index('t')

    def close(self):
        self.container.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def __repr__(self):
        return f'Results({self.container.source!r}, tables={list(self.tables)}, signals={list(self.signals)})'


def open(path):  # noqa: A001: results.open, as the module is used
    """Open a results file (a zip or a folder) to read as asked; close it, or use it in a with."""
    return Results(path)


def load(path):
    """Read a whole results file: every table, events, parameters and the log, and every part's hash (`check()`)."""
    r = Results(path)
    try:
        for t in r.tables:
            if r.tables[t].get('part') in r.container.parts:
                r.columns(t)
        r.events, r.parameters, r.log, r.check()  # noqa: B018: read, and kept
    finally:
        r.close()
    return r


# ---- writing ----

def _doubles(m):
    """The keys results.md gives as doubles, written as doubles when given whole numbers."""

    def f(v):
        if isinstance(v, bool):
            return v
        if isinstance(v, int):
            return float(v)
        if isinstance(v, list):
            return [f(x) for x in v]
        if isinstance(v, dict):
            return {k: f(x) for k, x in v.items()}
        return v

    section = m.get('results')
    if not isinstance(section, dict):
        return
    for sub, key in DOUBLES:
        if sub == 'tolerance' and isinstance(section.get('tolerance'), dict):
            section['tolerance'] = f(section['tolerance'])
            continue
        items = section.get(sub)
        for item in items if isinstance(items, list) else [items] if isinstance(items, dict) else []:
            if isinstance(item, dict) and key in item:
                item[key] = f(item[key])


def _cell(value, type_):
    if value is None:
        return None
    if type_ == 'f64':
        return pbr.format_double(value)
    if type_ == 'i64':
        if isinstance(value, str):
            pbr.parse_i64(value)
            return value
        if not pbr.I64_MIN <= int(value) <= pbr.I64_MAX:
            raise pbr.PbrError(f'{value} is past an i64')
        return str(int(value))
    if type_ == 'bool':
        return '1' if value else '0'
    return str(value)


def _source_copy(path):
    """Where a source is copied: sources/<its path>, a package's file under the package's path less its extension
    (stations/motor-msd.pst/main.cpp to sources/stations/motor-msd/main.cpp, container.md 4.1)."""
    names = path.split('/')
    for i, n in enumerate(names[:-1]):
        if n.endswith('.pst'):
            names[i] = n[:-4]
    return 'sources/' + '/'.join(names)


def default_origin():
    return {'app': 'script', 'engine_version': f'python {platform.python_version()}'}


def environment():
    """This machine, for [environment]: the OS, its version, the architecture, the CPU and its cores."""
    env = {'os': platform.system().lower(), 'os_version': platform.release(), 'arch': platform.machine()}
    cpu = platform.processor()
    if cpu:
        env['cpu'] = cpu
    if os.cpu_count():
        env['cores'] = os.cpu_count()
    return env


class TableRows:
    """A table being written row by row (ResultsWriter.open_table): append(row), a value per column in order."""

    def __init__(self, writer, entry, ids, types, f):
        self._w, self.entry, self.ids, self._types, self._f = writer, entry, ids, types, f
        self.rows = 0
        # by text column: its last cell, and what of it is written. A text is looked at, and counted, as it changes
        # a text column's last cell, what of it is written and how many values were followed then
        self._texts = {i: (None, None, 0) for i, ty in enumerate(types) if ty == 'text'} if writer.CLEANS else {}

    def append(self, row):
        if len(row) != len(self.ids):
            raise pbr.PbrError(f'table {self.entry["id"]}: {len(row)} values for {len(self.ids)} columns')
        cells = [_cell(v, ty) for v, ty in zip(row, self._types)]
        for i, (given, kept, followed) in self._texts.items():
            if cells[i] is None:
                continue
            changed = cells[i] != given
            if changed or followed != self._w._followed.count:  # one more value followed: it is looked at again
                out, n = _secrets.remove_value(cells[i], self.ids[i], self._w._followed)
                if changed or out != kept:
                    self._w._removed += n
                kept = out
                self._texts[i] = cells[i], kept, self._w._followed.count
            cells[i] = kept
        self._f.write(pbr.format_row(cells))
        self.rows += 1

    def flush(self):
        self._f.flush()


def _uses_1_1(m):
    return any('start_date' in s or 'labels' in s for s in _items(m, 'signal') if isinstance(s, dict))


class ResultsWriter:
    """Writes a results file (results.md). `manifest` is what the caller gives: the container's keys and [results]
    with its tables and signals, without what the writer adds (each table's `part` and `rows`, a copied source's
    `sha256`, `bytes` and `copied`, the [[part]] list). `created` defaults to now and `origin` to a script in Python.

    While it writes, the file is the folder `.<name>.writing/` beside the target, a valid results file a crash leaves
    behind; close() makes the zip and renames it onto the target (form="folder": the folder form).

    What looks like a key, a token or a password is left out of every text it is given, and counted in a last line of
    the log; a source that holds one is not copied (container.md 5.6)."""

    CLEANS = True  # it does so itself

    def __new__(cls, target, manifest=None, copy_limit=COPY_LIMIT):
        ours = cls is ResultsWriter and not os.path.isdir(target) and _service.file(target)  # it makes zips only
        return super().__new__(_SessionWriter if ours else cls)

    def __init__(self, target, manifest=None, copy_limit=COPY_LIMIT):
        self._prepare(manifest, copy_limit)
        self._w = pbr.Writer(target, self._to_write(), RESULTS)

    def _prepare(self, manifest, copy_limit):
        m = copy.deepcopy(manifest or {})
        self._caller_kind_version = 'kind_version' in m
        self._event_signals = False
        m['kind'] = 'results'
        self._set_version(m)
        m.setdefault('created', datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0))
        m.setdefault('origin', default_origin())
        section = m.setdefault('results', {})
        section.setdefault('table', [])
        section.setdefault('signal', [])
        _doubles(m)
        self.manifest, self.copy_limit, self._copied = m, copy_limit, 0
        self._tables = {}
        self._removed, self._removed_wall, self._key_open, self._not_copied = 0, None, False, []
        self._manifest_removed = 0  # of the manifest, as it was last written
        self._followed = _secrets.Followed()  # the values removed for their names
        self._log = None  # log.csv's file, when it has begun

    def _to_write(self):
        """The manifest without secrets."""
        _secrets.remove_value(self.manifest, followed=self._followed)  # first: what any of it names, in all of it
        manifest, self._manifest_removed = _secrets.remove_value(self.manifest, followed=self._followed)
        return manifest

    def _set_version(self, manifest):
        needs_1_1 = self._event_signals or _uses_1_1(manifest)
        if not self._caller_kind_version:
            manifest['kind_version'] = KIND_VERSION if needs_1_1 else '1.0'
        elif needs_1_1 and pbr._major_minor(manifest.get('kind_version'), 'kind_version') < (1, 1):
            raise pbr.PbrError('signal labels, start_date or per-signal events require kind_version >= 1.1')

    def _table_entry(self, table_id):
        for t in self.manifest['results']['table']:
            if t['id'] == table_id:
                return t
        t = {'id': table_id, 'kind': 'variable'}
        self.manifest['results']['table'].append(t)
        return t

    def _types(self, table_id, ids, columns=None):
        """Each column's type, from its signal; a column no signal names gets one (f64, or by its values)."""
        by_column = {}
        for s in self.manifest['results']['signal']:
            if s.get('table') == table_id:
                by_column.update((e, s.get('type', 'f64')) for e in element_ids(s))
        if not ids or ids[0] != 't':
            raise pbr.PbrError(f'table {table_id}: its first column is t')
        types = ['f64']
        for i in ids[1:]:
            if i not in by_column:
                if '[' in i:
                    raise pbr.PbrError(f'table {table_id}: column {i} has no signal (an element of one with a shape?)')
                values = [v for v in (columns or {}).get(i, []) if v is not None]
                ty = 'bool' if values and all(isinstance(v, bool) for v in values) else \
                    'text' if values and all(isinstance(v, str) for v in values) else 'f64'
                s = {'id': i, 'table': table_id}
                if ty != 'f64':
                    s['type'] = ty
                self.manifest['results']['signal'].append(s)
                by_column[i] = ty
            types.append(by_column[i])
        return types

    def open_table(self, table_id, ids):
        """A table to write row by row: `ids` its columns, t first. Returns a TableRows (append, flush)."""
        return self._begin(table_id, list(ids))

    def table(self, table_id, columns):
        """A whole table: `columns` {id: values}, t first, in the order to write."""
        if len({len(v) for v in columns.values()}) > 1:
            raise pbr.PbrError(f'table {table_id}: columns of different lengths')
        rows = self._begin(table_id, list(columns), columns)
        for row in zip(*columns.values()):
            rows.append(row)

    def _begin(self, table_id, ids, columns=None):
        entry = self._table_entry(table_id)
        types = self._types(table_id, ids, columns)
        rows = self._tables[table_id] = TableRows(self, entry, ids, types, self._rows_of(entry, ids))
        return rows

    def _rows_of(self, entry, ids):
        """Where a table's rows are written, its header first."""
        path = entry.setdefault('part', f'tables/{entry["id"]}.csv')
        f = self._w.append(path, 'text/csv', 'table')
        f.write(pbr.format_row(ids))
        self._w.manifest = self._to_write()
        self._w.write_manifest()
        return f

    def source(self, path, data, copied=None, role=None):
        """A source that made the run (container.md 4.1): its hash and size in its [[source]] (added with `role` when
        the manifest has none for `path`); plain text is copied in, up to the writer's limit, to `copied`
        (sources/<path> by default)."""
        if isinstance(data, str):
            data = data.encode('utf-8')
        sources = self.manifest.setdefault('source', [])
        entry = next((s for s in sources if s.get('path') == path), None)
        if entry is None:
            entry = {'path': path}
            if role:
                entry['role'] = role
            sources.append(entry)
        entry['sha256'] = 'sha256:' + hashlib.sha256(data).hexdigest()
        entry['bytes'] = len(data)
        try:
            data.decode('utf-8')
            text = True
        except UnicodeDecodeError:
            text = False
        self._keep(entry, path, data, copied, role, text and self._copied + len(data) <= self.copy_limit)

    def _keep(self, entry, path, data, copied, role, fits):
        """A source's copy: of plain text within the limit that holds no secret."""
        if fits and _secrets.holds_secret(data, path, self._followed):
            self._not_copied.append(path)
            fits = False
        if fits:
            entry['copied'] = copied or _source_copy(path)
            self._copied += len(data)
            self._w.add(entry['copied'], data, type=pbr.media_type(path), role='source')
        else:
            entry.pop('copied', None)

    def _part(self, path, role, header, rows, cell):
        begun = path in self._w._open
        f = self._w.append(path, 'text/csv', role)
        if not begun:
            f.write(pbr.format_row(header))
        for row in rows:
            f.write(pbr.format_row([cell(h, row.get(h)) for h in header]))
        f.flush()

    def events(self, rows):
        """events.csv: rows of t, kind, name, value, note, and optional signal (1.1); more may follow."""
        # A generator can only be read once. Replay the prefix consumed to choose the header.
        probe, rows = itertools.tee(map(dict, rows))  # Snapshot generators that reuse a row dictionary.
        added = not self._event_signals and any(row.get('signal') is not None for row in probe)
        del probe
        if added:
            self._event_signals = True
            self._set_version(self.manifest)
            self._w.manifest = self._to_write()
            self._w.write_manifest()  # A stopped run must declare 1.1 before the signal column appears.
            if f := self._w._open.get('events.csv'):  # the column comes to the rows written before it
                with builtins.open(f.name, encoding='utf-8', newline='') as was:
                    before = list(pbr.iter_csv(was))[1:]
                f.seek(0)
                f.truncate()
                f.writelines(pbr.format_row(row) for row in [EVENTS_HEADER + ['signal'], *(r + [None] for r in before)])
        header = EVENTS_HEADER + (['signal'] if self._event_signals else [])
        self._part('events.csv', 'events', header, map(self._clean, rows),
                   lambda h, v: _cell(v, 'f64') if h == 't' else None if v is None else str(v))

    def _clean(self, event):
        out = dict(event)
        for h in ('kind', 'name', 'value', 'note'):
            if event.get(h) is not None:
                out[h], n = _secrets.remove_value(str(event[h]), str(event.get('name') or '') if h == 'value' else '',
                                                  self._followed if h in ('value', 'note') else None)
                self._removed += n
        return out

    def parameters(self, rows):
        """parameters.csv: rows of kind, name, value, type, unit, path, description; more may follow. A value that isn't
        text is spelt as its type (given, or f64 for a float, i64 for an int, bool for a bool)."""
        out = []
        for row in self._spelt(rows):
            named = _secrets.secret_by(str(row.get('name') or ''), row.get('path'))
            for h, name in (('value', named), ('description', '')):
                if row.get(h) is not None and (h != 'value' or row['type'] == 'text'):
                    row[h], n = _secrets.remove_value(str(row[h]), name, self._followed)
                    self._removed += n
            out.append(row)
        self._part('parameters.csv', 'parameters', PARAMETERS_HEADER, out,
                   lambda h, v: None if v is None else str(v))

    @staticmethod
    def _spelt(rows):
        for row in map(dict, rows):
            v, ty = row.get('value'), row.get('type')
            ty = row['type'] = ty or ('text' if v is None or isinstance(v, str) else 'bool' if isinstance(v, bool) else
                                      'i64' if isinstance(v, int) else 'f64')
            if v is not None:  # a number given as its text is spelt again
                row['value'] = str(v) if ty == 'text' else _cell(decode(v, ty) if isinstance(v, str) else v, ty)
            yield row

    def log(self, rows):
        """log.csv: rows of wall (a datetime, or its RFC 3339 text), t, level, source, text; more may follow. Past
        11 000 lines the first 10 000 and the last 1 000 are kept (container.md 4.5)."""
        self._begin_log()
        for row in rows:
            wall, t, level, source, text = (row.get(h) for h in LOG_HEADER)
            wall, n = None if wall is None else pbr.format_time(wall), 0
            if source is not None:
                source, n, _ = _secrets.remove(str(source))
            if text is not None:
                text, k, self._key_open = _secrets.remove(str(text), self._key_open, self._followed)
                n += k
            if n and not self._removed_wall:
                self._removed_wall = wall
            self._removed += n
            self._log_line(wall, [wall, _cell(t, 'f64'), None if level is None else str(level), source, text])
        self._log.flush()

    def _begin_log(self):
        if self._log is None:
            self._log = self._w.append('log.csv', 'text/csv', 'log')
            self._log.write(pbr.format_row(LOG_HEADER))
            self._lines, self._after, self._left_out, self._left_out_wall = 0, 0, 0, None
            self._last = collections.deque()  # the last lines past the first LOG_FIRST, each with its wall

    def _log_line(self, wall, row):
        line = pbr.format_row(row)
        self._log.write(line)
        self._lines += 1
        if self._lines == LOG_FIRST:
            self._head = self._log.tell()
        if self._lines <= LOG_FIRST:
            return
        self._after += 1
        self._last.append((wall, line))
        if len(self._last) > LOG_LAST:
            if not self._left_out:
                self._left_out_wall = self._last[0][0]
            self._left_out += 1
            self._last.popleft()
        if self._after > 2 * LOG_LAST:  # the file stays near its final size while a program goes on writing
            self._cut_log()

    def _log_own(self, wall, text):
        self._log.write(pbr.format_row([wall, None, 'info', 'log', text]))

    def _cut_log(self):
        self._log.seek(self._head)
        self._log.truncate()
        self._log_own(self._left_out_wall, f'{self._left_out} lines left out')
        self._log.writelines(line for _, line in self._last)
        self._after = len(self._last) + 1

    def close(self, form='zip'):
        for table_id, rows in self._tables.items():
            rows.entry['rows'] = rows.rows
        self._set_version(self.manifest)
        self._w.manifest = self._to_write()
        removed = self._removed + self._manifest_removed
        if removed or self._not_copied:
            self._begin_log()
        if self._log is not None and self._left_out:
            self._cut_log()
        created = pbr.format_time(self.manifest['created'])
        for path in self._not_copied:
            self._log_own(created, f'{path} not copied: it holds what looks like a secret')
        if removed:
            self._log_own(self._removed_wall or created, f'{removed} secret{"" if removed == 1 else "s"} removed')
        self._w.close(form)

    def abort(self):
        self._w.abort()


class _AloneWriter(ResultsWriter):
    """A ResultsWriter that writes by itself, in a session too."""


class _SentRows:
    """A table's rows on their way to the pbr service: a batch each second at least, or each MiB."""

    def __init__(self, writer, table_id):
        self._w, self._table, self._held, self._size, self._sent = writer, table_id, [], 0, time.monotonic()

    def write(self, text):
        self._held.append(text)
        self._size += len(text)
        if self._size > 1 << 20 or time.monotonic() - self._sent > 1:
            self.flush()

    def flush(self):
        if self._held:
            self._w._send('results/rows', ''.join(self._held), {'table': self._table}, 'text/csv')
            self._held, self._size, self._sent = [], 0, time.monotonic()


class _SessionWriter(ResultsWriter):
    """A session's ResultsWriter: the pbr service writes the file from what it is sent (docs/pbr/api.md 2.3), and shows
    it as being written meanwhile. What the service can't be told as the caller gave it is written alone."""

    TIMES = {('created',), ('results', 'run', 'started'), ('results', 'run', 'finished'),
             ('results', 'signal', 'start_date')}  # the times the service knows
    OWN = {'format', 'kind', 'version', 'kind_version', 'state', 'part', 'edit'}  # the keys it writes itself
    CLEANS = False  # the service takes the secrets out, and counts them

    def __init__(self, target, manifest=None, copy_limit=COPY_LIMIT):
        self._file = _service.file(target)
        self._prepare(manifest, copy_limit)
        try:
            own = self.OWN & set(manifest or {}) - {'kind'} or any('part' in t for t in _items(self.manifest, 'table'))
            if own or copy_limit > COPY_LIMIT or not self._file:  # the service copies no more than its own limit
                raise _service.Unsaid
            m = self._said()
            for key in ('table', 'signal'):
                del m['results'][key]  # told as each table begins
            for source in m.get('source', []):
                source.pop('copied', None)  # told at the end, with what was copied
            body = {'kind': 'results', 'path': self._file.path, 'manifest': m}
            self._id = self._file.take('POST', 'write', body=body)['id']
        except (_service.Unsaid, _service.Gone):
            self.__class__ = _AloneWriter
            self.__init__(target, manifest, copy_limit)

    def _said(self):
        m = _service.said({k: v for k, v in self.manifest.items() if k not in self.OWN}, self.TIMES)
        for table in m['results']['table']:
            table.pop('part', None), table.pop('rows', None)
        return m

    def _send(self, what, body, query=None, type_='application/json', method='POST'):
        self._file.ask(method, f'write/{self._id}{what and "/"}{what}', query, body, type_).close()

    def _rows_of(self, entry, ids):
        signals = [s for s in self._said()['results']['signal']
                   if s.get('table') == entry['id'] and set(element_ids(s)) & set(ids)]
        table = {k: v for k, v in entry.items() if k not in ('part', 'rows')}
        self._send('results/table', {'table': _service.said(table), 'signals': signals, 'columns': ids})
        return _SentRows(self, entry['id'])

    def _keep(self, entry, path, data, copied, role, fits):
        # the service takes the copy or leaves it out, and follows what a source names; it logs what it left out
        query = {'path': path} | ({'copied': copied} if copied else {}) | ({'role': role} if role else {})
        said = self._file.take('POST', f'write/{self._id}/source', query, data, 'application/octet-stream') if fits else {}
        if said.get('copied'):
            entry['copied'] = said['copied']
            self._copied += len(data)
        else:
            entry.pop('copied', None)

    def _records(self, what, rows, header):
        """Rows as the service takes them, some thousand at a time: `t` a number, any other cell its text or null."""
        def cell(h, v):
            if v is None or h != 't':
                return None if v is None else str(v)
            text = pbr.format_double(float(v))
            return text if text in ('NaN', 'Inf', '-Inf') else float(v)

        rows = ({h: cell(h, row.get(h)) for h in header} for row in rows)
        batch = list(itertools.islice(rows, 5000))
        while True:
            self._send(what, {'rows': batch})
            if not (batch := list(itertools.islice(rows, 5000))):
                return

    def events(self, rows):
        self._records('results/events', rows, [*EVENTS_HEADER, 'signal'])

    def parameters(self, rows):
        self._records('results/parameters', self._spelt(rows), PARAMETERS_HEADER)

    def log(self, rows):
        rows = ({**row, 'wall': row.get('wall') and pbr.format_time(row['wall'])} for row in rows)
        self._records('results/log', rows, LOG_HEADER)

    def close(self, form='zip'):
        if form not in ('zip', 'folder'):
            raise pbr.PbrError(f'form {form!r}: zip or folder')
        for rows in self._tables.values():
            rows.flush()
        if self._not_copied:
            wall = pbr.format_time(self.manifest['created'])
            self.log({'wall': wall, 'level': 'info', 'source': 'log',
                      'text': f'{path} not copied: it holds what looks like a secret'} for path in self._not_copied)
        self._send('finish', {'manifest': self._said()})
        if form == 'folder':  # the service makes zips only: the folder is made of its zip here
            parent, name = os.path.split(self._file.given)
            made = os.path.join(parent, f'.{name}.zipped')
            os.rename(self._file.given, made)
            pbr.rewrite(made, self._file.given, form='folder')
            os.remove(made)

    def abort(self):
        try:
            self._send('', None, method='DELETE')
        except (OSError, pbr.PbrError):
            pass  # it went, or was finished


def save(path, tables, manifest=None, *, units=None, sources=(), events=None, parameters=None, log=None,
         title=None, description=None, form='zip'):
    """Write a results file in one go. `tables`: {table id: {column id: values}} (t first), or one table's columns
    ({"t": [...], "x": [...]}, the table "main"). `manifest`: as ResultsWriter takes it; by default a script's, with
    this machine in [environment]. `units`: {signal id: unit}. `sources`: [{path, text or data, copied?, role?}]."""
    if 't' in tables:
        tables = {'main': tables}
    m = copy.deepcopy(manifest) if manifest is not None else {'environment': environment()}
    if title is not None:
        m['title'] = title
    if description is not None:
        m['description'] = description
    w = ResultsWriter(path, m)
    try:
        for src in sources:
            w.source(src['path'], src.get('data', src.get('text')), src.get('copied'), src.get('role'))
        for table_id, columns in tables.items():
            w.table(table_id, columns)
        for s in w.manifest['results']['signal']:
            if units and s['id'] in units:
                s['unit'] = units[s['id']]
        if events is not None:
            w.events(events)
        if parameters is not None:
            w.parameters(parameters)
        if log is not None:
            w.log(log)
        w.close(form)
    except BaseException:
        w.abort()
        raise


def rewrite(source, target, *, title=None, description=None, views=None, add_view=None, form='zip', app='script',
            app_version=None, note=None):
    """Write a results file again with its title, description or views changed, keeping every part, key and column
    it doesn't know as it was (container.md 5.1). `views` replaces them all; `add_view` appends one; an empty title,
    description or list of views removes it. The change leaves a mark in the file (container.md 2.8): `app` made it, and
    `note` is the person's own words. Where nothing changes, nothing is written."""
    in_place = os.path.isfile(target) and not os.path.islink(target) and os.path.samefile(source, target)
    file = _service.file(target) if form == 'zip' and in_place else None
    if file:
        body = {'app': app, 'app_version': app_version, 'note': note, 'title': title, 'description': description}
        headers = {}
        try:
            if add_view is not None:
                with pbr.open(source) as c:
                    views = [*(_items(c.manifest, 'view') if views is None else views), add_view]
                    headers['If-Match'] = f'"sha256:{hashlib.sha256(c.read(pbr.MANIFEST)).hexdigest()}"'
            if views is not None:
                body['views'] = _service.said(list(views))
            body = {k: v for k, v in body.items() if v is not None}
            return file.of_file('PATCH', 'file', body=body, headers=headers).close()
        except (_service.Unsaid, _service.Gone):
            pass  # alone
    with pbr.open(source) as c:
        if c.opens != 'kind' or c.kind != 'results':
            raise pbr.PbrError(f'{source}: a {c.kind} {c.kind_version} file, not results {KIND_VERSION}')
        if c.stopped:
            raise pbr.PbrError(f"{source} is still being written, or stopped: it can't be changed")
        changed, parts = [], {}

        def put(m, keys, value, word):
            """One key set, or removed when `value` is empty; a change only when the manifest then differs."""
            before, at = copy.deepcopy(m), m if len(keys) == 1 else m.setdefault(keys[0], {})
            at[keys[-1]] = _secrets.remove_value(value)[0]
            _doubles(m)
            if not value:
                del at[keys[-1]]
                if not at:
                    del m[keys[0]]
            if m != before:
                changed.append((keys, word))

        m = copy.deepcopy(c.manifest)
        for key, text in (('title', title), ('description', description)):
            if text is not None:
                put(m, (key,), text, key)
        shown = _items(m, 'view') if views is None else list(views)
        if add_view is not None:
            shown = [*shown, add_view]
        if views is not None or add_view is not None:
            put(m, ('results', 'view'), copy.deepcopy(shown), 'views')
        if changed:
            parts = pbr.mark_meta(c, m, c.manifest, changed, app, app_version, note and _secrets.remove_value(note)[0])
        elif os.path.exists(target) and os.path.samefile(source, target):
            return

    def edit(manifest):
        manifest.clear()
        manifest.update((k, v) for k, v in m.items() if k not in ('format', 'state', 'part'))

    pbr.rewrite(source, target, edit=edit, form=form, add=parts)
