Results files in Python
=======================

A results file, ``.pbr``, holds a run: its signals, events, parameters, log, and what made it. It is the
``results`` kind of the Paperboat container, a zip of plain text whose parts read the same unzipped in
a folder. The specs are `docs/pbr/container.md
<https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/container.md>`_ and `docs/pbr/results.md
<https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/results.md>`_ (pb#500).

Every app shows a results file, and it opens in the app that wrote it (its manifest's ``origin.app``), else
in the app you are in (from Paperboat 0.7.0). The Launcher, handed a ``.pbr``, does the same: a script's
results (``origin.app = "script"``) open in Julix, else the first installed app that has ``pbr`` in its
``views`` (:doc:`config`); with none installed, it says so. The details are in `docs/apps.md
<https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md>`_.

Python reads and writes it with ``paperboat.results``, and any container with ``paperboat.pbr``. Both
use only the standard library, and they are on the Python runtime's path
(``runtimes/python/lib/paperboat``), so every session imports them with nothing to install. Every
double is written in the container's one spelling, so a run written here has the same bytes, and the
same hashes, as the same run written by Simplicial, Julix or the kit.

Write a run
-----------

.. code-block:: python

   import paperboat.results as results

   results.save("runs/step.pbr",
                {"t": [0.0, 0.5, 1.0], "x": [1.0, 0.5, 0.25]},   # one table, "main": t first
                units={"x": "m"}, title="Step", description="A first try.")

``save`` writes a script's run: ``origin.app`` is ``script`` and ``engine_version`` names Python's
version; ``[environment]`` is this machine. For more, give the manifest as the spec has it (its
``[origin]``, ``[[source]]``, ``[[component]]``, ``[[seed]]``, ``[results]`` with its tables, signals and
views) and let the writer add what it computes (each table's ``part`` and ``rows``, every part's size
and hash):

.. code-block:: python

   manifest = {
       "origin": {"app": "script", "engine_version": "python 3.12"},
       "results": {
           "run": {"status": "finished", "start": 0, "stop": 1},
           "table": [{"id": "main", "kind": "variable"}],
           "signal": [{"id": "x", "table": "main", "unit": "m"},
                      {"id": "pos", "table": "main", "unit": "m", "shape": [3]}],
       },
   }
   results.save("runs/step.pbr", {"main": {"t": [0.0], "x": [1.0],
                                           "pos[1]": [0.0], "pos[2]": [0.0], "pos[3]": [1.0]}},
                manifest,
                sources=[{"path": "step.py", "text": open("step.py").read(), "role": "script"}],
                events=[{"t": 1.0, "kind": "stop", "name": "stop"}],
                parameters=[{"kind": "parameter", "name": "k", "value": 2.5}],
                log=[{"wall": "2026-12-09T14:42:07Z", "level": "info", "source": "run", "text": "started"}])

A column's type is its signal's (``f64``, ``i64``, ``bool``, ``text``); a column no signal names gets
one, ``f64`` unless its values are all booleans or all text. ``None`` is a missing cell. A source is
copied under ``sources/`` when it is plain text, up to 8 MiB in all (``ResultsWriter(...,
copy_limit=...)``); past that, or binary, it is listed by its hash and size only.

A run as it goes
----------------

.. code-block:: python

   w = results.ResultsWriter("runs/live.pbr", manifest)
   rows = w.open_table("main", ["t", "x"])
   for t, x in simulate():
       rows.append([t, x])
       rows.flush()                      # what a crash leaves can be read up to here
   w.close()                             # the manifest completed, the zip made and renamed in one step

While it writes, the file is the folder ``runs/.live.pbr.writing/``, its manifest saying ``state =
"writing"``. A crash leaves that folder, which reads as a results file stopped at its last whole row.
A new writer refuses to start while it is there: open it, or remove it. ``close(form="folder")``
leaves the folder form instead of the zip.

Read one
--------

.. code-block:: python

   r = results.load("runs/step.pbr")     # a zip or a folder: every table read, the file closed
   r["x"].t, r["x"].value, r["x"].unit   # a signal: a vector's or matrix's value is a tuple a row
   r.columns("main")                     # {"t": [...], "x": [...]}
   r.title, r.origin, r.run, r.solver, r.views, r.sources, r.parameters, r.events, r.log
   r.check()                             # each part's hash: "ok", "wrong" or "unchecked"
   r.unknown                             # what a newer writer added: kept, and counted
   r.to_pandas("main")                   # a DataFrame indexed by t, when pandas is installed

``results.open(path)`` reads only what is asked, row by row (``r.rows("main")``), for a file too big to
hold; close it, or use it in a ``with``. A file of another kind, or of results 2.0, raises
``PbrError``: open it with ``paperboat.pbr``, as a container.

Change one
----------

``results.rewrite(source, target, title=..., description=..., views=..., add_view=...)`` writes a file
again (``target`` may be ``source``) and keeps every part, key and column it doesn't know as it was:
a file from a newer Simplicial loses nothing. ``paperboat.pbr.rewrite`` does the same for any container,
with an ``edit(manifest)`` function and parts to replace.

Any container
-------------

.. code-block:: python

   from paperboat import pbr

   with pbr.open("shot.pbr") as c:       # pbr.Refused, with its reason, for what a reader refuses
       c.kind, c.opens, c.manifest, c.parts
       c.read("scene.toml")
       header, rows = c.csv("tables/main.csv")

   w = pbr.Writer("out.pbr", {"kind": "sketch", "kind_version": "1.0", "created": now, "origin": {"app": "script"}})
   w.add("strokes.ndjson", text, type="application/x-ndjson", role="strokes")
   w.close()

``pbr.format_double`` and ``pbr.parse_double`` are the number spelling; ``pbr.dump_manifest`` is the
canonical manifest.

The conformance fixtures
------------------------

The library is held to the fixtures every library is held to, byte for byte: every ``read/`` case
reads to its expected values (each double by its bits) and every ``write/`` case writes each part's
exact bytes. ``tests/python`` runs them over ``tests/pbr``, a copy of ``docs/pbr/conformance`` at the
commit in ``tests/pbr/PIN``, which CI checks (``scripts/pbr-fixtures.py pin-check tests/pbr``):

.. code-block:: sh

   python3 -m unittest discover -s tests/python
   scripts/pbr-fixtures.py pin tests/pbr <commit> --repo .     # take newer fixtures

Results files in C++
--------------------

The C++ library is ``paperboat::pbr``: its headers are ``include/paperboat/pbr/pbr.hpp`` (any container)
and ``results.hpp`` (the results kind), its source ``src/pbr``. It ships in ``paperboat-devel``, so
``find_package(paperboat)`` gives the target ``paperboat::pbr``; Simplicial builds the same folder at a
paperboat commit. It reads its kinds from the kinds registry, ``docs/pbr/kinds/<kind>.toml`` (installed to
``share/paperboat/pbr/kinds/``), built into the library so it works alone. ``tests/pbr_test.cpp`` holds it
to ``docs/pbr/conformance`` itself, byte for byte, in CI's ``linux`` job.
