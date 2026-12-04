Packages
========

A Paperboat package is the one thing you install: a folder or repository with a
``paperboat-package.toml`` that lists add-ons, each for whichever app or runtime handles its kind (a
Simplicial toolkit, a Julia package, a Modelica library, …). The design is pb#252. This page grows with
each phase, and describes only what has shipped.

The package manifest
--------------------

``paperboat-package.toml`` sits at the root of the package's folder or repository. Two worked
examples are in ``tests/data/packages/``. ``optimization`` adds a Julia package and a Simplicial
toolkit; ``patio`` is an app, a runtime, a Modelica library and a paid edition.

.. code-block:: toml

   paperboat-package = 1                 # the format version

   [package]
   name        = "optimization"          # a-z, 0-9 and -, unique in an index
   version     = "0.2.0"                 # a published version never changes
   label       = "Optimization"
   description = "Solver blocks for Simplicial and JulixOptim for Julia"
   license     = "GPL-3.0-only"          # SPDX
   publisher   = "paperboatlab"
   repo        = "https://github.com/paperboatlab/paperboat-package-optimization"
   paperboat   = ">=0.3.0"               # the Paperboat it needs

   [dependencies]                        # other packages, by range
   # control = "^0.3.0"

   [[addon]]
   kind     = "toolkit"                  # whichever installed app or runtime declares it installs it
   name     = "optimization"
   source   = { git = "https://github.com/paperboatlab/simplicial-toolkit-optimization.git", tag = "v0.1.1", commit = "4fb48b07af4a0797471ce548675a433bfa3111fd" }
   provides = ["lp", "nlp", "qp"]        # block types, modules, libraries: what files can ask for
   host     = ">=0.1.0"                  # the range of the declaring app's or runtime's version

``[package]``
   ``name`` and ``version`` are required, and the rest are optional. ``version`` is strictly a version
   (``1.2.3``, ``1.2.3-beta.1``), because it names folders.

``[dependencies]``
   Other packages, each with a range read by the version rule below. A package with no add-ons and
   only dependencies is a bundle.

``[[addon]]``
   ``kind``, ``name`` and ``source`` are required.

   - ``kind`` is matched against the kinds installed apps and runtimes declare, so a new app brings
     new kinds without a change to Paperboat.
   - ``provides``: what the add-on provides (block types, modules, libraries).
   - ``host``: a version range over the app or runtime that declares the kind.
   - ``optional = true``: the add-on may fail without failing the package.
   - An add-on is unique by kind and name within a package.

``source``
   Always pinned, in exactly one of five forms:

   - ``{ git, commit, tag? }``: a full 40-character commit (a tag can move). The repository is
     ``https://``, ``git://``, ``ssh://`` or ``user@host:path``. It is never a local path
     (``file://``) and never a transport helper (``ext::``). Each part is spelled out: the user and the
     host start with a letter or a digit, a host has only letters, digits, ``.`` and ``-``, a port only
     digits, and an ``user@host:path`` path doesn't start with ``-``. So nothing ssh or git could read
     as an option gets through;
   - ``{ url, sha256 }``: an https archive and its SHA-256;
   - ``{ path }``: inside the package, relative, never ``..``;
   - ``{ registry, version }``: the ecosystem's own registry (General, PyPI, the OpenModelica index) at
     one version in that registry's own scheme (``2024.2``, ``1.0rc1``, ``4.0.0+maint.om``). A pin has a
     digit and only letters, digits and ``. _ + ! -``, so ``latest`` and ranges are refused;
   - ``{ store, artifact, platforms? }``: a paid artifact (see below).

**Paid fields.** ``package.entitlement`` (``publisher/product``, one or a list), ``package.editions``,
an add-on's ``edition`` and ``store`` sources are read and checked now. They do nothing until paid
packages are switched on (pb#262). A gated add-on (a store source or an edition) needs
``package.entitlement``.

**What is refused.** Paperboat refuses an unknown key (a typo, or a newer format), an unpinned
source, a path that leaves the package, a range the version rule can't read, a package that depends
on itself, and an add-on listed twice. The error names the key (``addon[1].source.commit: missing``). For a TOML syntax error, it names the
line and column.
There is no key for scripts: installing an add-on runs only the installer of the app or runtime
that declares its kind.

Kinds: who installs what
------------------------

An add-on's ``kind`` goes to the one installed app or runtime that declares it. Nothing in Paperboat
names a kind or an app, so a new app brings new kinds by shipping its own declaration:

- the platform's ``kinds.toml``: ``app`` and ``runtime`` (:doc:`config`);
- a runtime's ``[packages] kind``: ``julia-package`` (julia), ``python-package`` (python),
  ``modelica-library`` (omc);
- an installed app's ``<PAPERBOAT_HOME>/apps/<app>/addons.toml``:

  .. code-block:: toml

     [[handles]]
     kind    = "toolkit"
     label   = "Simplicial toolkits"
     scope   = "user"                     # user (every folder) or project (--project)
     install = ["toolkit", "install", "{name}", "--path", "{dir}"]
     remove  = ["toolkit", "uninstall", "{name}"]
     list    = ["toolkit", "list", "--json"]
     after   = "Restart the station to load its blocks"

  The app's ``cli`` (from its ``commands.toml``) runs the ``install``, ``remove`` and ``list`` words,
  with ``{name}`` and ``{dir}`` filled in. ``{dir}`` is always a folder: Paperboat fetches a git
  source itself. ``list`` prints a JSON array of ``{name, version?, installed?, builtin?}``.

  An ``addons.toml`` of the wrong shape (no ``kind``, a kind with other characters than letters,
  digits, ``.``, ``_`` and ``-``, or ``handles`` not a list of tables) is skipped whole, with a warning.
  An app counts only while it is installed (its ``<PAPERBOAT_HOME>/apps/<app>.toml`` marker), and a
  runtime by its newest manifest.

Adding one add-on: ``paperboat addon``
--------------------------------------

The low-level way, for developers and tinkerers. It adds one add-on of any declared kind, with no
package, index or account:

.. code-block:: text

   paperboat addon kinds                                     # the kinds, who takes each, and the scope
   paperboat addon add toolkit ~/src/my-toolkit              # a folder, given to the handler as it is
   paperboat addon add toolkit https://github.com/me/tk.git@v0.2.0 --name tk
   paperboat addon add julia-package Plots --project ~/work  # a runtime's kind: into one project
   paperboat addon add runtime ~/ros2/runtime.toml           # a runtime manifest, into the catalog
   paperboat addon list [<kind>] [--loose]
   paperboat addon remove toolkit tk

``<source>`` can be any of these:

- a folder;
- a git URL, with ``@<tag>`` for a tag;
- a file (a ``runtime.toml``);
- for a runtime's kind, a name with an optional ``@<version>``.

The name comes from the folder or repository unless ``--name`` gives it.

Paperboat clones a git source itself:

- one commit deep, with no submodules and no credential prompt;
- with git's ``ext`` transport off, and ``file://`` only when you typed it;
- into ``<PAPERBOAT_HOME>/cache/addons/``.

A checkout or a folder with a link that points outside it (``key -> ~/.ssh/id_ed25519``, or
``../../x``) is refused before any handler sees it, because a handler copying the checkout would carry what the link
points at. Links that stay inside are fine. The checkout is handed to the handler and removed once it
has installed, or when anything fails, a timed-out clone included. The commit is recorded. Adding the
same ``url@tag`` again says so when the tag has moved since.

The installed add-ons: ``<PAPERBOAT_HOME>/packages/installed.toml``
   The one record of what packages and loose add-ons installed, and where. Each ``[[addon]]`` has
   these fields:

   - ``kind`` and ``name``;
   - ``owner``: ``loose``, or the package it came with;
   - ``by``: who installed it;
   - ``source``;
   - ``commit``, for a git source;
   - ``project``, for a project's add-on;
   - ``added``.

   ``paperboat addon`` and ``paperboat package`` write it; don't edit it by hand. ``addon remove``
   refuses an add-on that came with a package, and points to ``package remove``.

Checking the record: ``paperboat package doctor``
-------------------------------------------------

``package doctor`` compares ``installed.toml`` with what each kind's handler says is installed: an
app's ``list``, the runtime folders in ``<PAPERBOAT_HOME>/runtimes``, and the installed apps. It
reports, one line each, with the command that fixes it:

- an add-on recorded but not installed;
- an add-on installed but not recorded (one ``simplicial toolkit install`` put there directly, or a
  runtime folder copied by hand);
- a record whose kind nothing takes any more;
- a kind two apps declare;
- an ``addons.toml`` it had to skip.

``--fix`` adopts what is installed but not recorded (as ``loose``) and drops loose records with
nothing behind them. It never deletes an add-on. It never drops a record a package brought (it says
to install the package again), nor one whose app's ``addons.toml`` it had to skip: those kinds are
unknown for now, not gone. It exits 1 while something is left to fix, so a
script can check it. A runtime's kind is per project, and each project's own files (Julia's
``Project.toml``) say what it has.

The old words
-------------

``paperboat package add|remove <runtime> <name> --project <dir>`` still works, says its new form
(``paperboat addon add|remove <kind> <name> --project <dir>``), and records what it adds. A runtime
given with its version (``julia@1.11``) keeps the old behaviour. ``package list``, ``package
folders``, ``package search`` and ``package info julia`` are unchanged. Simplicial's own
``toolkit install`` keeps working too; ``package doctor --fix`` records what it installed.

Planning an install
-------------------

Installing comes with pb#255. For now, ``paperboat package info --from <folder>`` shows a package's
add-ons, and ``paperboat package install --from <folder> --dry-run`` plans its install. Each add-on
gets one of these states:

``install``
   It goes to the app or runtime that declares its kind.
``pending``
   No installed app or runtime takes its kind. It waits, and installs when one arrives.
``incompatible``
   The declaring app's or runtime's version is outside the add-on's ``host`` range.
``conflict``
   Two installed things declare the kind, and one must go.
``unlicensed``
   A paid add-on. Paid packages aren't switched on yet (pb#262).

The plan fails (exit code 1) when the package needs another Paperboat (``package.paperboat``), or when a
required add-on is incompatible or in conflict. A pending or unlicensed add-on never stops the rest.
``--json`` gives the plan as the Launcher reads it.

.. code-block:: text

   $ paperboat package install --from ./optimization --dry-run
   optimization 0.2.0: the plan (a dry run: nothing is installed)
     julia-package     JulixOptim        install       → julia 1.11.9 runtime
     toolkit           optimization      pending       waits for an app or runtime that takes toolkit

The version rule
----------------

Every version range in Paperboat is read by one rule: package dependencies, add-on ``host`` ranges,
and the toolkits a ``.pss`` file needs (Simplicial's toolkit check, simplicial#237, which the rule
started from). The CLI (``paperboat/version.hpp``) and the Launcher and TUI (``@paperboat/client``'s
``fits``) implement it the same way. ``tests/data/fits.json`` holds the cases both must pass, so a new
case goes there.

======================  ====================================================================
Range                   Fits
======================  ====================================================================
``^1.2.3``              1.2.3 or newer with the same major. ``^0.3.1`` takes 0.9.0: 0.x is
                        not locked to its minor, unlike npm's caret
``>=1.2.3``             1.2.3 or newer, any major
``<=1.2.3``             1.2.3 or older
``<1.2.3``              older than 1.2.3
``1.2.3``               exactly 1.2.3 (``=1.2.3`` too)
``*``                   any version
``>=0.2.0 <0.5.0``      every part fits; spaces or commas separate them (``>=0.2.0, <0.5.0``)
(none)                  any version
======================  ====================================================================

- A version in a range is three numbers, each up to nine digits, with an optional leading ``v`` and
  an optional ``-`` or ``+`` suffix (``1.0.0-beta.2``, ``1.0.0+build.7``). The suffix is read and
  ignored. Only spaces and tabs separate the parts. A newline, a no-break space, a sign (``-1.0.0``)
  or any other text makes the range one the rule can't read.
- A version being tested is read by its first three numbers. A leading ``v`` (a tag) and anything
  after the numbers (``0.1.0-beta.19``) are ignored.
- A version that isn't one (``dev``, a checkout, no version at all) fits every range.
- A range the rule can't read (``latest``, ``~1.2.3``, ``1.0.0abc``, an empty part) fits nothing, so an install
  that asks for one fails and says why rather than guessing.
