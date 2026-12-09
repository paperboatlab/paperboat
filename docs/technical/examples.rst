Examples and their checks
=========================

An example is a folder with an ``example.toml``. Every app opens it read-only, in place, and its Copy
makes the user's own. Examples come from installed packages (the ``example`` add-on kind,
:doc:`packages`) and, until it is retired, from paperboat-examples. ``paperboat example check`` runs an
example headless and compares its results with the golden files checked in beside it, within
tolerances. It is paperboat-examples' harness (``golden.py``), moved into paperboat with the format
(pb#296), so a package's CI tests its own examples.

``example.toml``
----------------

.. code-block:: toml

   kind = "simplicial"            # what it is: a flow, a station, a notebook, a model, a hub
   app = "simplicial"             # the app it opens in (a hub opens in Malachite)
   name = "09 Modular Synth"      # its display name ("Open example: <name>")
   description = "Vector wires [6]: a six-voice synth"   # one line, plain text
   pending = "ex#44: not ported"  # optional: listed as pending, never run

   [[check]]                      # one or more; a hub has one per app it uses
   name = "starter"               # shown when there are several
   dir = "."                      # optional: the folder the commands run in, from the example
   requires = ["cmake"]           # optional: programs on PATH, else the check is skipped
   build = [["cmake", "-S", ".", "-B", "build"]]  # optional: commands run first, in order
   run = ["build/station", "--run"]               # the headless run; must exit 0
   timeout = 600                  # optional, seconds, for each command
   output = "simplicial"          # how to read the results (below)
   file = "build/Model_res.csv"   # csv, json, toml: the file the run writes, from dir
   vars = ["time", "x"]           # csv, json, toml: which results; default all
   golden = "golden.json"         # the golden file, from the example
   pending = "malachite#N: …"     # optional: this check waits on the app; listed, never run
   atol = 1e-9                    # optional: a number matches within atol, or rtol of the larger
   rtol = 0.0
   tol = { x = 1e-3 }             # optional: an atol per result

``kind``, ``app``, ``name`` and ``description`` are required, on a pending example too: ``example
list`` reads them. ``dir``, ``file`` and ``golden`` are paths inside the example: relative, with no
``..`` part, not from ``~``, and no ``\``. One that isn't fails its check, so neither a run nor
``--update`` reaches outside the example.

Commands are argument lists, run without a shell. In any word, ``{dir}`` is the check's folder and
``{example}`` the example's (absolute: to mount one in a container). ``{repo}`` is the folder its group
is in (a paperboat-examples checkout, for its ``tools/``). Any other ``{<app>}`` is that app's folder:
``$<APP>_DIR`` (``{simplicial}``: ``$SIMPLICIAL_DIR``), else the installed app's. When neither is there,
the check is skipped. So is one whose word names a path in that folder that isn't there
(``{simplicial}/engine``: a checkout has it, an installed release doesn't), saying so and to set
``$<APP>_DIR`` to a checkout, rather than building against a folder that isn't there. A folder that is
there but that a ``cmake`` command can't take, neither a CMake project (``CMakeLists.txt``) nor a
package's config (``<Name>Config.cmake``), is skipped the same way: a Simplicial release's ``engine/``
holds only ``toolkit/`` (QA of 0.6.0, N7).

.. list-table::
   :header-rows: 1

   * - ``output``
     - Results
     - Golden file
   * - ``simplicial``
     - The protocol messages a station prints with ``--run`` (JSON lines ending in ``run.finished``):
       the status, each signal's last number, the log lines
     - ``expected.json``, the file ``simplicial check`` reads: ``{"status", "signals": {node: value |
       [value, tolerance]}, "logs": [a substring of a line]}``. ``--update`` rewrites the values and
       keeps each tolerance and the logs
   * - ``csv``
     - The named columns of a CSV with a header row (OpenModelica's ``<Model>_res.csv``), each a list
       of numbers
     - JSON, one result per line
   * - ``json``, ``toml``
     - The named entries of a JSON or TOML file the run writes, or of what it prints when there is no
       ``file`` (a ``--json`` command)
     - JSON, one result per line
   * - ``exit``
     - Nothing: the check passes when every command exits 0
     - none

A golden file is never edited by hand: run ``--update``, read the diff, and commit it with the change
that moved it.

``paperboat example check``
---------------------------

.. code-block:: text

   paperboat example check <folder>                  # an example, or every example under a folder
   paperboat example check <package>/<example>       # an installed one, by its id
   paperboat example check --package <package>       # every example of an installed package (an app's CI)
   paperboat example check <folder> --update         # rewrite its golden files from a run
   paperboat example check <folder> --list           # what there is
   paperboat example check <folder> --strict         # a skip fails too: CI, where the tools are installed

Each check prints ``ok``, ``FAIL``, ``skip`` (a program in ``requires``, or an app a command names, is
missing here) or ``pending``. Only ``FAIL`` fails the run (exit 1). ``--json`` gives every check's
``{example, status, problems}`` and the ``counts``. Under a folder, ``legacy/``, ``build/`` and
``node_modules/`` are left out.

A folder named by its path is run in place, as a checkout is, and ``--update`` writes there. An
installed or cached example, named by its id or by ``--package``, is read-only: its checks run in a
scratch copy (a new folder of its own in the temporary folder, made with ``mkdtemp``) that is removed
afterwards, and ``--update`` is refused (update the golden files in the
package's own source, then release it).

How each kind runs headless (a station's own ``--run``, Julia scripts with ``julia``, Modelica models
with ``omc`` through a shim, a hub's notes with Malachite's index) is in paperboat-examples'
``docs/golden.md``, while its groups are not yet in their apps' packages.
