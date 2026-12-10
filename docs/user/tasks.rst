Common tasks
============

Step by step, the things you do most, each with the Launcher's way and the terminal's. Each task is a
short recipe: what you start from, the steps, and what you see when it worked.

Install an app
--------------

Launcher › Apps, the app's card. In a terminal: ``paperboat app install <app>`` (it pulls the
runtimes the app uses too).

.. note:: TODO: the steps and what the card shows meanwhile. Screenshot needed:
   ``paperboat-task-install-app-light.webp``.

Open an app on a folder
-----------------------

``paperboat app open <app> [<folder>]``; in the app, File › Open folder… (Ctrl Shift O).

.. note:: TODO: the steps in the Launcher.

Open an example
---------------

In an app, Ctrl K › **Open example: <name>** opens it where it is; its banner's **copy it to
<folder>** makes a copy to change. In a terminal: ``paperboat example open <example>`` and
``paperboat example copy <example> --to <folder>``.

.. note:: Screenshot needed: ``paperboat-task-example-banner-light.webp``: an example's banner.

Take a screenshot
-----------------

In any app or the Launcher, :kbd:`Alt S` (or Ctrl K › **Screenshot and annotate…**): choose what to capture, allow
the browser to share the tab, mark it up, then **Copy** or **Save…** into the folder's ``screenshots/``. Step by step:
:doc:`screenshots` (in the Launcher from Paperboat 0.6.0, in Malachite from 0.4.0 and Simplicial from 0.4.0; in Julix
and Articula after 0.3.0 and 0.4.0).

Update Paperboat and the apps
-----------------------------

``paperboat update`` (``--check``, ``--install``) and ``paperboat app update <app>``; the Launcher asks
when an update is out (:doc:`launcher`).

From Paperboat 0.6.0, ``app update`` also installs again, for the app's new version, the add-ons of the kinds it hosts
(Simplicial's toolkits), each with its package, and says so for each (*installed toolkit optimization again for
Simplicial 0.4.1 (it went in for 0.4.0)*): a toolkit built for an older Simplicial may not load in the new one. One it
couldn't install again is said with why. ``paperboat package doctor`` says each add-on installed for another version
of its app than the one installed now, and ``paperboat package doctor --fix`` installs it again.

A toolkit installed with Paperboat 0.5.0 or older isn't recorded with the version of Simplicial it went in for, so
neither ``app update`` nor ``package doctor`` sees it as stale (`paperboat#537
<https://github.com/paperboatlab/paperboat/issues/537>`_). After ``app update simplicial``, when ``paperboat check``
says a toolkit isn't loaded, install it again: ``paperboat package remove <toolkit>``, then ``paperboat package
install <toolkit>``.

.. note:: TODO: the steps, and what a restart ends.

Install a toolkit
-----------------

A toolkit is a package: Launcher › Packages › Available, or ``paperboat package install <toolkit>``
(Simplicial must be installed). In Simplicial: Run › Toolkits…. A station that is running keeps the
blocks it loaded; Simplicial offers **Restart station** (:ref:`package-changes-in-apps`).

.. note:: TODO: the steps.

.. _yours-in-every-folder:

Add a package
-------------

A package is yours: it is installed once, for you, and every folder and every app on this computer
has it. There is no install for one folder only. A folder's own Julia ``Project.toml`` is Julia's, not
Paperboat's, and still comes first in that folder. Where each kind goes: :doc:`/technical/packages`.

- A Paperboat package (a toolkit, a set of Julia or Python packages, Modelica libraries, examples):
  Launcher › Packages › Available, ``/packages`` in the terminal UI, or ``paperboat package install
  <package>``.
- One runtime package: Launcher › Runtimes › Packages, or ``paperboat addon add julia-package <name>``
  (``python-package``, ``modelica-library`` likewise). ``paperboat package add <runtime> <name>``
  still works and says its new form.
- A Julia package from a git repository, at a tag: from Paperboat 0.5.0, ``<git url>@<tag>`` adds it at the
  commit the tag names, so a tag that moves later doesn't change what you have (``@<commit>`` pins a commit).
  JulixPlot, for Julix's figures, installs this way::

     paperboat package add julia https://github.com/paperboatlab/JulixPlot.jl@v0.2.0

  By name, it is the package ``julixplot`` in paperboatlab's index, with its example: ``paperboat package install
  julixplot``.

Before anything is installed, it is checked with what you already have: one that would change the
version of a package you have is refused with the reason, and nothing changes. Python packages are
installed for you on this computer only, so another computer needs them added again (`Known limitations <install.html#known-limitations>`_).
``paperboat addon add julia-package <name> --dry-run`` (``python-package`` likewise) runs only that check and
adds nothing; a kind with nothing to check (a toolkit, say) refuses ``--dry-run``. A check that is stopped
before it finishes (killed, say) changes nothing and says so (*the check of <name> against your packages stopped
before it finished … nothing was changed: try again*); it is not a conflict, so run it again. These are from
Paperboat 0.4.0: in 0.3.1, ``addon add --dry-run`` added the package anyway.

``--project`` is gone: given to ``package`` or ``addon``, it fails and prints the same command without
it, to type instead.

.. note:: TODO: the steps in the Launcher.

.. _packages-from-before:

Packages a folder had from before
---------------------------------

Before Paperboat 0.3.1, a package could be added to one folder only. What a folder had then stays there and
keeps working in that folder. To have it in every folder, run ``paperboat package doctor``, which lists
each one, then ``paperboat package doctor --fix`` (Launcher › Packages › Developer › **Repair**): it
installs each for you, through the same check, and drops the folder's record. Nothing in the folder is
removed. One that conflicts with what you have stays as it was, and doctor says why; to let it go, run
the command doctor prints (``paperboat addon remove <kind> <name> --project <folder>``).

.. _package-changes-in-apps:

When a package changes while an app is open
-------------------------------------------

A package installed, updated or removed anywhere (the Launcher, a terminal, another app) shows in the
Launcher's bell and in the terminal UI, and each open app that uses its kind picks it up:

- **Julix** and **Malachite**: a new Julia package works with ``using`` in the running session, with no
  restart; a new Python package (Malachite) imports at the next ``import``. An update, or a removed
  package, takes effect after a session restart: a session keeps what it already loaded, and the
  notification offers to restart it.
- **Articula**: a new or updated Modelica library is loaded into the open session and shows in the
  Library, with no restart. A removed one stays loaded until Articula starts again.
- **Simplicial**: a running station keeps the blocks it loaded; the notification offers **Restart
  station** or **Later**.

Each app's manual says more: `Julix <https://paperboatlab.org/apps/julix/>`_,
`Malachite <https://paperboatlab.org/apps/malachite/>`_, `Articula <https://paperboatlab.org/apps/articula/>`_,
`Simplicial <https://paperboatlab.org/apps/simplicial/>`_.

Make a package from your own files
----------------------------------

Launcher › Packages, **Make a package…** in the bar. Choose a hub (when Malachite is installed) or a
folder: its files show under their folders, each with what takes it (a file nothing takes is greyed).
Name the package, check the licence and choose where it goes: in the hub's ``packages/`` or in a folder of
yours. **It becomes** shows the add-ons it will have. With **Install it for me now** on, it is installed
as well, and the notification offers **Save as .pbpkg…**, one file to share (:doc:`launcher`).

In a terminal:

.. code-block:: sh

   paperboat package make mytools a.jl b.jl --license MIT        # ./mytools, from the files named
   paperboat package make mytools a.jl --hub ~/hubs/pump-study    # in the hub's packages/ instead
   paperboat package install --from mytools                       # install it for you
   paperboat package pack mytools                                 # mytools-0.1.0.pbpkg

``--dry-run`` says what each file would become and writes nothing. Julia ``.jl`` files become a Julia
package and Modelica ``.mo`` files a Modelica library, named after the package (``my-tools`` becomes
``MyTools``: ``using MyTools``); an app's own files become an add-on of its kind. Make copies your
files and never moves them. A hub's own packages install with ``package install --from <its folder> --hub
<hub folder>``, and ``paperboat package check <hub folder>`` says what a hub needs, what you have, and
where an install would come from. The details: :doc:`/technical/packages`.

.. _one-writer-at-a-time:

When another command is changing packages
-----------------------------------------

One command changes packages at a time. While one runs (an install, an update, a remove, ``addon add``
or ``addon remove``, ``package doctor --fix``, or ``app install``, ``app update`` or ``app uninstall``),
another one that changes packages is refused at once, with exit 2, and says which is running::

   paperboat: paperboat package update qa-crayons is running; try again when it is done

Nothing was changed: run it again when that one is done. The Launcher and the terminal UI say the same
words. The first command holds the lock for as long as it runs, which for an install that precompiles
Julia packages can be minutes. Commands that only read (``package list``, ``package status``, ``package
check``, ``package doctor`` without ``--fix``, the Packages page, a ``--dry-run``) never wait and are
never refused.

There is no stale lock to clear: the lock goes with the process that held it, so one that crashed or was
killed blocks nothing. If the command it names is still running and stuck, stop it (Ctrl C in its
terminal); the next package command puts a cut-short update right.

When an index can't be fetched
------------------------------

Packages are found in indexes (``paperboat index list``); a git index is copied to this computer and
fetched again when the copy is an hour old, or by ``paperboat index update``. A read never waits for a
fetch, and says on stderr when it uses the copy it has:

- ``index <name>: offline: using the cache from <time> (…)``: the fetch failed (no network, say). The
  copy is used, and the network isn't tried again for 10 minutes.
- ``index <name> is being fetched by another command: using the copy from <time>``: another command (the
  Launcher's Packages page, say) is fetching it right now.
- ``index <name> is in use by another command: using the copy from <time>``: the fetch finished, but
  another command (an install, say) has been reading the copy for more than 10 seconds, so the copy is
  kept as it was.

``paperboat index update`` exits 1 when it couldn't fetch or couldn't swap in its new copy; run it again
later. Only a command with no copy at all yet waits for a fetch already under way. Two reads at once (the
first Packages page on a fresh install) no longer show *could not fetch*.

Station modules
---------------

A C++ station will run as a WebAssembly module, ``station.wasm``. ``paperboat module build <station>``
builds it into the station's ``build-wasm/`` (``--to <folder>`` for another folder) in Paperboat's build
image, which has the compiler and CMake: your computer needs podman or docker, and no compiler or CMake of
its own. The image is pulled the first time it builds. It prints the module's path, then its sha256, ABI
and build image. Simplicial's ``pack`` builds a C++ station's module this way when it is missing or stale,
and Articula's export to a ``.pst`` too (from Simplicial 0.3.0, which needs Paperboat 0.5.0, and Articula 0.2.0,
which needs Paperboat 0.4.0). From Paperboat 0.5.0 and Simplicial 0.3.0, Simplicial's Start runs a C++ station
from its module, in Paperboat's station host (``paperboat-station``): nothing is compiled on your computer, and
a run gives the same numbers on every machine. ``pack`` takes only modules of station ABI 2 and builds an older
one again.

**Toolkits.** From Paperboat 0.5.0, a station that uses an optional toolkit (its ``toolkit_requirements.toml``,
its ``station.toml``'s ``toolkits`` or its descriptor's ``import`` names control, optimization or opencv) gets it
linked into its module from the build image, with the toolkits it needs (control brings optimization): you
install nothing for a C++ station. ``paperboat module toolkits <station>`` lists them. A toolkit the image
doesn't carry (meshop, a third party's) means no module yet: ``module build`` refuses, naming it, and Simplicial
runs the station natively and its run notch says why; ``pack`` packs it with no module and says why. A toolkit
name Paperboat doesn't know at all is refused, with the names it knows. In a module, a block that reads a file (a problem, a picture) reads it from the station's folder,
named relative to it, and Save writes into its ``output/`` folder; nothing outside the station's folder can be read.

Without podman or docker it refuses, and so does ``pack``, writing no ``.pst``: *a station's module is built in
Paperboat's build image, which needs podman or docker, and neither is here: install podman (podman.io),
then try again*. The same happens when ``PAPERBOAT_BACKENDS`` names no container backend
(``native``, say).

This is from Paperboat 0.4.0. In 0.3.1 there is no build image yet, so
``module build`` refuses (*this Paperboat has no build image (wasm-build), so it can't build a station's
module yet*).

In 0.4.0 the module is built and packed, but not run: Simplicial 0.2.0's Start builds and runs the station
natively. Running the module in Paperboat's station host is from Paperboat 0.5.0 with Simplicial 0.3.0
(`paperboat#301 <https://github.com/paperboatlab/paperboat/issues/301>`_). On an older Paperboat, Simplicial 0.3.0
says *install Paperboat 0.5.0 or newer*.

The first run of a module on this computer compiles it to machine code (up to a second for a large
station); the result is kept in the precompile cache, so every later start loads it in milliseconds:
``<PAPERBOAT_HOME>/cache/modules/`` (``~/.local/share/paperboat/cache/modules/`` unless
``PAPERBOAT_HOME`` or ``XDG_DATA_HOME`` is set). ``paperboat runtime prune`` removes the modules no run
used for 30 days (``--dry-run`` lists them first). To clear it all, delete that folder: each module is
compiled again the next time it runs.

See what is running, and stop it
--------------------------------

Launcher › Apps (sessions) and Runtimes (instances); ``paperboat session list``,
``paperboat session stop <session>``.
Stopping a session ends its app server and everything that server started, such as Simplicial's scratchpad
and the stations it ran; paperboatd and the Launcher keep running.

.. note:: TODO: the steps, and what stopping a runtime does to an open app.
