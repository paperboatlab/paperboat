Command search (Ctrl K)
=======================

Ctrl K opens the command search in every Paperboat window: type a few letters of what you want to do
and press Enter. This page lists what it finds in the Launcher and what every app's search has in
common; each app's own commands are on its page (:doc:`apps/index`).

.. note:: Screenshot needed: ``paperboat-command-search-light.webp`` (and ``-dark``): the
   Launcher's search open, a few letters typed, matches marked.

Using it
--------

Read from ``paperboat-ui``'s ``Search.tsx`` and ``commands.ts``:

- Letters match anywhere in a name (fuzzy); the matched letters are marked.
- The scopes above the list (All, then groups) narrow it; Tab steps through them.
- ↑ ↓ choose, Enter runs, Esc closes and gives the focus back.
- A command that can't run now stays in the list, greyed, saying why.

In every app
------------

Every app's search lists all the commands of its menu bar (each with its shortcut), so a command you
can find in a menu you can also find here. They all share the File menu (``paperboat-ui``'s
``fileMenu``): **New …** (Ctrl N), **Open file…** (Ctrl O), **Open folder…** (Ctrl Shift O),
**Connect to a hub…**, **Save** (Ctrl S), **Save as…** (Ctrl Shift S), **Close file** (Ctrl W),
**Close folder** (or **Close hub**) and **Settings…** (Ctrl ,). **Open example: <name>** opens one of
the app's examples; only the search lists them. The View menu has the screenshot commands, **Screenshot and
annotate…** (:kbd:`Alt S`), **Screenshot the window to the clipboard** and **Retake the last screenshot**
(:doc:`screenshots`; from Malachite 0.4.0 and Simplicial 0.4.0, and in Julix and Articula after 0.3.0 and 0.4.0).
In Malachite it is **Search …**, over the hub's notes
as well as the commands.

In the Launcher
---------------

.. help-id:: launcher.dialog.search

The Launcher's search has **Go to <page>** for each page (:doc:`launcher`), **About Paperboat**, the three
screenshot commands (:doc:`screenshots`; from Paperboat 0.6.0), and every ``paperboat`` command. A command with nothing to fill in runs at once; one that takes an
argument (``<app>``, ``<folder>``) is put on the Console's line for you to finish.

.. note:: Copied from ``src/cli/commands.toml`` (at v0.4.0) and the apps' ``commands.toml``; check them
   again before each release, or generate this list from them.

Paperboat's commands
~~~~~~~~~~~~~~~~~~~~

Words no command has are said as typed: ``paperboat package folders`` gives ``no command 'package
folders'``, with the words that can follow ``package`` (``list``, ``add``, ``install``, …).

Apps
""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``app list``
     - The apps: installed, running and available, from the indexes and this Paperboat's own list, and where each came from (its index, signed or not; your checkout; a file or folder, unverified; a GitHub release)
   * - ``app open <app> [<folder>] [--start] [--no-open]``
     - Start an app if needed and open its window. ``--start`` (the desktop entry's) opens the window the app has, else its Start page; with a folder as well, the folder wins and is kept
   * - ``app install <app>[@<version>] | <app> --from <folder>``
     - Install an app and the runtimes it uses; an app in an index is its package, with its examples
   * - ``app update <app>``
     - Update an app on your channel (an app from an index: its package), and install again for the new version the add-ons of its kinds (Simplicial's toolkits; from 0.6.0, not those installed with 0.5.0 or older: `paperboat#537 <https://github.com/paperboatlab/paperboat/issues/537>`_)
   * - ``app uninstall <app> | --all``
     - Remove an app (an app from an index: its package); your projects stay
   * - ``app check [<folder>]``
     - Check an app's folder: its app.toml and its commands
   * - ``app stop <app>``
     - Stop a running app

Examples
""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``example list [--app <app>] [--package <package>] [--index] [--refresh]``
     - The examples, each with the app it opens in: your packages' (``<package>/<example>``) and paperboat-examples';
       ``--index``: then the examples of packages you don't have, each with the package to install
   * - ``example search <text> [--app <app>] [--index]``
     - The examples with every word of the text in their id, name, description, app or package; ``--index``: the
       examples of packages you don't have too, each with the package to install
   * - ``example check <example|folder>… [--list] [--update] [--strict] [--package <package>]``
     - Run examples headless and compare their results with their golden files (:doc:`../technical/examples`)
   * - ``example open <example> [--to <folder>] [--no-open]``
     - Open an example where it is, in its app (--to: where its Copy goes). One in a package you don't have: it offers
       to install the package (with ``--json``, it says the command)
   * - ``example copy <example> --to <folder> [--open]``
     - Copy an example into a folder of yours (and open the copy)

Sessions
""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``session list``
     - Apps and stations running now
   * - ``session logs <session>``
     - Follow a session's output
   * - ``session restart <session>``
     - Restart a session
   * - ``session stop <session>|--all``
     - Stop one session, or all of them

Toolkits
""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``toolkit list``
     - Built-in and optional toolkits
   * - ``toolkit info <toolkit> [--refresh]``
     - A toolkit's version, licence, blocks and README, from its repository

Runtimes
""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``runtime list``
     - Runtimes, where they can run, and how many are running
   * - ``runtime pull <runtime>``
     - Fetch a runtime's pinned image
   * - ``runtime ps``
     - Running instances: kernels and stations
   * - ``runtime stats <instance>``
     - CPU, memory and processes of an instance
   * - ``runtime logs <instance>``
     - An instance's last 200 lines
   * - ``runtime interrupt <kernel>``
     - Interrupt a kernel's running cell
   * - ``runtime prune [--dry-run]``
     - Remove package volumes of deleted projects, and station modules unused for 30 days
   * - ``runtime events``
     - Follow runtime events as they happen
   * - ``module build <folder> [--to <folder>] [--json]``
     - Build a C++ station's module, ``station.wasm``, in Paperboat's build image, into ``<folder>/build-wasm/`` or
       ``--to``. Needs podman or docker, and no compiler or CMake on your computer; without either it refuses and
       says to install podman. From Paperboat 0.4.0; 0.3.1 has no build image yet, so it
       refuses: *this Paperboat has no build image (wasm-build), so it can't build a station's module yet*.
       From 0.5.0 it links the optional toolkits the station names (control, optimization, opencv) and refuses a
       toolkit name Paperboat doesn't know, naming the ones it knows; Simplicial 0.3.0's Start runs the module
   * - ``module toolkits <folder> [--json]``
     - The optional toolkits (control, optimization, opencv) a C++ station's module links from the build image,
       with their versions, and those it names that the image doesn't carry (``missing``): such a station has no
       module yet, and Simplicial starts it natively and says why. From Paperboat 0.5.0

Packages
""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``package list [<runtime>]``
     - The Paperboat packages installed, or a runtime's packages (yours, in every folder)
   * - ``package add <runtime> <package>[@<version>]|<git url>[@<tag>|@<commit>] [--dry-run]``
     - Add a runtime package for you, in every folder (Julia: or a git URL, at a tag's commit or a commit); the new
       form is ``addon add``. ``--dry-run`` checks it against yours and adds nothing. From 0.5.0, ``<git url>@<tag>``
       pins the commit the tag names: ``paperboat package add julia https://github.com/paperboatlab/JulixPlot.jl@v0.2.0``.
       A name the runtime's registry hasn't, that a package in the indexes brings, says that package: JulixPlot by
       name is ``paperboat package install julixplot``
   * - ``package remove <package> | <runtime> <package>``
     - Remove a Paperboat package and its add-ons (or a runtime package: ``addon remove``)
   * - ``package info --from <folder> | julia <package> [--refresh]``
     - A Paperboat package's add-ons, or a package in Julia's General registry
   * - ``package install <name>[@<range>] | --from <folder>|<file.pbpkg>|<git url>[@<tag>] [--hub <hub folder>] [--dry-run] [--index <index>] [--pre] [--accept-rewrite] [--replace]``
     - Install a Paperboat package: each add-on where its kind goes (:doc:`../technical/packages`)
   * - ``package update [<package>…] [--pre] [--dry-run]``
     - Update packages to the newer version where each came from
   * - ``package new <name> [--to <folder>]``
     - Start a Paperboat package: a folder with its manifest
   * - ``package make <name> <file>… [--to <folder> | --hub <hub folder>] [--license <spdx>] [--dry-run]``
     - Make a package from your own files: each to the kind that takes it
   * - ``package pack [<folder>] [--to <folder>]``
     - Check a package and write it as one ``.pbpkg`` file to share
   * - ``package search [<text>] | julia <name> [--refresh]``
     - Search the Paperboat indexes (names, descriptions, and their add-ons' names and descriptions), every package without a word (``package search julia <name>``: Julia's General registry)
   * - ``package check --needs <json> | <hub folder>``
     - What a file or a hub needs: what you have, and the install known to fit; a range it can't read is said on its row
   * - ``package provides <kind> <symbol>``
     - Which packages provide a block, a module or a library
   * - ``index list``
     - The indexes packages are found in
   * - ``index add <name> <folder>|<git url> [--key <ssh-ed25519 public key>]``
     - Add an index: a folder or a git repository of packages
   * - ``index remove <name>``
     - Remove an index you added
   * - ``index update [<name>]``
     - Fetch the indexes again
   * - ``package doctor [--fix]``
     - Check that every add-on is where its record says; ``--fix`` makes them agree, and installs for you what a folder had from before.
       From 0.6.0 it also says an add-on installed for another version of its app (a toolkit for an older Simplicial),
       which ``--fix`` installs again; a toolkit installed with 0.5.0 or older isn't seen
       (`paperboat#537 <https://github.com/paperboatlab/paperboat/issues/537>`_)
   * - ``package status``
     - What is installed for you: each package with its add-ons and where each goes, the loose and the waiting add-ons, and the kinds
   * - ``addon kinds``
     - The add-on kinds installed apps and runtimes take, and where each goes; with ``--json``, each kind's ``make``: the file endings ``package make`` turns into it
   * - ``addon add <kind> <folder>|<git url>[@<tag>|@<commit>]|<file>|<name>[@<version>] [--name <name>] [--dry-run]``
     - Add one add-on, with no package: a toolkit, a runtime package, a library, an example (``local/<name>``).
       A runtime's package from a git URL is the repository at the tag's commit (``@<commit>``: that commit).
       ``--dry-run`` checks a runtime's package against yours and adds nothing; another kind has nothing to check and
       refuses it
   * - ``addon list [<kind>] [--loose]``
     - The add-ons packages and you added
   * - ``addon remove <kind> <name>``
     - Remove an add-on you added

Paperboat
"""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``update [--check | --install [--yes]]``
     - Paperboat's newest release on your channel; --install downloads, checks and installs it
   * - ``channel [release|beta|dev]``
     - Show or set the update channel
   * - ``daemon status|stop [--if-idle]``
     - The runtime daemon (paperboatd). From 0.5.0, ``status`` notes a daemon of the version before that still
       runs a runtime (:ref:`updating`)
   * - ``settings [set [<json>]]``
     - Every app's settings (``settings.json``); ``set`` merges the ones given
   * - ``launcher [--page apps|stations|packages|runtimes|hubs|console] [--runtime <runtime>]``
     - Open the Launcher, on a page and a runtime
   * - ``about``
     - Versions of Paperboat, the daemon, apps and toolkits
   * - ``help [<command>]``
     - Every command, or one in detail

Commands an installed app adds
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

An app adds its own groups once it is installed:

Stations (Simplicial)
"""""""""""""""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``station list [--source all|toolkit|installed|built-in]``
     - Station projects you can run
   * - ``run <station> [--port <n>] [--no-build] [--clean] [--time <s>] [--var <k>=<v>]``
     - Build if needed, start, and open in Simplicial
   * - ``build <station> [--clean]``
     - Compile a C++ station
   * - ``deps install <station>``
     - Where a Python or Julia station's packages go (paperboat package add)
   * - ``check <station> [--fast]``
     - Verify a station: manifest, catalog, smoke and golden
   * - ``pack <station>``
     - Write a portable .pst package
   * - ``new <name> --cpp|--python|--julia``
     - Create a station that passes check
   * - ``open <file.pst|file.psf|folder>``
     - Open a station package, a project or a folder
   * - ``station uninstall <station>``
     - Remove an installed station

Toolkits (Simplicial)
"""""""""""""""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``toolkit blocks <toolkit> [--kind flow|station|board|analysis]``
     - The blocks a toolkit adds
   * - ``toolkit install <toolkit>[@<version>]|<git url>|<folder>``
     - Build and install a toolkit as a plugin
   * - ``toolkit update <toolkit>|--all``
     - Update one toolkit, or all of them
   * - ``toolkit uninstall <toolkit>``
     - Remove a toolkit and its blocks

Hubs (Malachite)
""""""""""""""""

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Command
     - What it does
   * - ``hub list [--json]``
     - The hubs: where each lives, its state
   * - ``hub show <hub> [--json]``
     - Where a hub lives, what it holds, its history
   * - ``hub new <name> [--in <folder>]``
     - Make a hub
   * - ``hub add <folder>``
     - Add a hub folder that is already there
   * - ``hub rename <hub> <name>``
     - Rename a hub; the folder keeps its name
   * - ``hub config <hub> [author|keep|ignore [<value>]]``
     - Show or change a hub's settings
   * - ``hub move <hub> <folder>``
     - Move a hub to another folder, or point it to where it is now
   * - ``hub history <hub> [<path>] [--json]``
     - A hub's versions, newest first: the whole hub, or one file or folder
   * - ``hub restore <hub> <version> [<path>]``
     - Bring back a version; the current one is kept too
   * - ``hub remove <hub>``
     - Take a hub off the list; its files stay
