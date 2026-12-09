The Launcher
============

The Launcher is Paperboat's own window: it installs and opens the apps, and shows what is running on
this computer. This page walks through it page by page: what each shows and what you can do there.

.. note:: Screenshot needed: ``paperboat-launcher-apps-light.webp`` (and ``-dark``): the whole window
   on Apps, one app running, the rail labelled.

The window
----------

Read from ``apps/launcher/src/App.tsx``:

- The **rail** down the left holds the pages, in this order: **Apps**, **Stations** (once Simplicial
  is installed), **Packages**, **Runtimes**, **Hubs** (once Malachite is installed) and **Console**.
  Alt 1 … Alt 6 go to them in that order; Ctrl \\ collapses or expands the rail.
- The rail's foot: **Commands** (Ctrl K, :doc:`commands`), **Settings** (Ctrl ,, :doc:`settings`)
  and **About**.
- ``paperboat launcher --page <page>`` opens the Launcher on a page; when it is already open, the open
  window goes there. ``--page toolkits``, the page Packages took the place of, opens Packages.
- **Screenshot and annotate…** (:kbd:`Alt S`, or Ctrl K) takes a screenshot of the window, with no browser prompt, to
  mark up and copy; the Launcher has no folder, so it can't save one (:doc:`screenshots`; from Paperboat 0.6.0).
- The **bell** in the bar keeps what happened: an app started, an install that failed, and every
  package change paperboatd hears of, wherever it was made (see Packages).

Apps
----

The apps as cards, and the sessions running now. **Open** starts an app if needed and shows its page
in a window of its own.

An app is a package (:doc:`/technical/packages`): the cards are the apps of your indexes, those you
have installed and those of the built-in list (``paperboat app list``). Each card says where its app
came from:

- **its index**, *signed* when the index has a key: every app in an index is paperboatlab's. The card
  shows its **Package**; click it to open the package on the Packages page. Beside it, what the package
  brings: the packages the app pins (*brings julixplot*), else its add-ons when it has more than the app
  and its examples (*7 add-ons*), else its examples (*10 examples*). **Install** installs that
  package, and **Update to** a newer version when its index has one.
- **your checkout** (Install from a folder…, ``paperboat app install <app> --from <folder>``): yours,
  with no package; its Version is *your checkout*. It updates with your git, not the index, so it has
  no Update.
- **from a file** or **from a folder**, *unverified*: a ``.pbpkg`` or a folder you installed by hand,
  the file's name beside its package. An app from another publisher comes only this way.
- **its GitHub release**: an app no index has yet, installed from Paperboat's own list (``apps.toml``),
  or one installed before 0.6.0 that no index has adopted. Not installed, it says *its GitHub releases*.

The page's head counts the apps, those installed and those in an index you haven't installed, and says
when your indexes were last read (*paperboatlab read 2 h ago*).

An app has its own mark. An app Paperboat has no mark for shows its own icon (``icon`` in its
``app.toml``), and an app with none the Paperboat mark.

.. note:: TODO: installing, updating and removing an app from its card; what a session row shows.

Stations
--------

The station projects Simplicial can run (built-in and installed), each with its keys: run, check,
build, pack.

.. note:: Screenshot needed: ``paperboat-launcher-stations-light.webp``.

Packages
--------

Every package you have and every package the indexes offer, of every kind: toolkits for Simplicial,
Julia and Python packages, Modelica libraries, examples, runtimes (:doc:`/technical/packages`). The
page reads ``paperboat package status`` and ``paperboat package search``; what it does are the CLI's
lines, so the same change from a terminal does the same thing. Every package is yours, in every
folder: there is no install for one folder only (:ref:`yours-in-every-folder`). Its five tabs, each
with its count, fit the list column whole:

**Installed**
   In groups: **Your apps**, the packages that bring an app, with the app's mark and **Open on the
   Apps page**; **Installed by you**; **From your hubs**, a hub's own packages, marked with the hub's
   name, *unverified* and *updates with the hub* (their source is the hub's folder, ``hub:Pump study
   packages/pumpkit``); and **Comes with your apps**, the packages an app brings at the version it
   needs. One that comes with an app is marked *with* the app, says so in its detail, and has no Remove
   or Update: it updates when the app updates and goes when the app goes.
**Available**
   Every package of the indexes, with a search over names, descriptions, what the add-ons provide and
   the examples. **Install** installs the newest version that fits with what you have, its
   dependencies first.
**Updates**
   The installed packages their index has a newer version of; **Update all** in the bar updates them
   (not the ones that come with an app).
**Waiting**
   Add-ons that wait for an app or runtime that takes their kind; they go there when it is installed.
   One whose install failed then (a toolkit whose entry has no prebuilt plugin needs CMake and a C++ compiler to build it) keeps
   waiting; **Doctor** says why, and **Repair** tries it again once what it lacked is there.
**Developer**
   **Doctor** checks that what is recorded is where it should be (``paperboat package doctor``);
   **Repair** puts it back (``--fix``), including an app's packages that are missing and the
   packages a folder had from before, which it installs for you (:ref:`packages-from-before`). Below
   it, loose add-ons and every kind with who declares it.

A package's detail shows its icon (the package's own, else the generic one), its licence, where each
add-on goes, its examples (each with the icon of the app it opens in, once its index entry names the
app), its dependencies, which installed apps use it and where it came from.
**Install from Git or disk…** in the bar takes a package's folder, a ``.pbpkg`` file or a Git URL.

**Make a package…** in the bar makes one from your own files (``paperboat package make``). Choose a
hub (when Malachite is installed) or a folder: its files show under their folders, each with what
takes it, as the apps and runtimes you have declare (a file nothing takes is greyed: *nothing takes
.csv*). Name it (a name an installed package already has is warned, not refused), check the licence
and choose where: in the hub's ``packages/`` or in a folder of yours. **It becomes** shows the
add-ons it will have. With **Install it for me now** on, it is installed as well; one notification
says how it went, with **Show in Packages** and **Save as .pbpkg…** (``paperboat package pack``).
Make copies the files, never moves them; a version you share later is a new version.

While a change runs, a notification says so; when paperboatd hears how it ended it says what changed,
for example *control 0.3.1 installed · 1 add-on · from the Launcher*. A change from a terminal or from
an app shows the same way. One that was refused says why in the resolver's own words, that nothing
changed and where it started (*robotics-lab can't be installed · RigidBodyDynamics needs StaticArrays
2; you have 1.9 (from control) · nothing was changed · from the terminal*); its **Details** show all
that the command said. The open apps that use the kind pick the change up themselves
(:ref:`package-changes-in-apps`).

One change runs at a time. A change asked for while another runs (in the Launcher, a terminal or an
app) is refused at once, nothing changed, with the one that runs: *paperboat package update qa-crayons
is running; try again when it is done* (:ref:`one-writer-at-a-time`). Browsing the page never waits for
a change or for an index being fetched: it shows the copy of the index it has.

.. note:: Screenshot needed: ``paperboat-launcher-packages-light.webp`` (and ``-dark``).

Runtimes
--------

What ``paperboatd`` serves: the runtimes and where they can run (the backends), the chosen runtime's
instances (CPU and memory, logs, interrupt), its packages (yours, in every folder: add one from the
runtime's registry, or remove one), its image and the events.

.. note:: Screenshot needed: ``paperboat-launcher-runtimes-light.webp``.

Hubs
----

Malachite's hubs on this computer: make, add, rename, move, see the history of and restore a hub.
The Launcher sets hubs up; each app picks its own.

.. note:: Screenshot needed: ``paperboat-launcher-hubs-light.webp``.

Console
-------

Every command as a command line, with the same words and completion as the terminal
(:doc:`terminal`).

.. note:: Screenshot needed: ``paperboat-launcher-console-light.webp``.

Updates
-------

Paperboat checks for a newer release on your channel (at start and every six hours, with
**Check and ask**) and asks before it installs; **Update now** is the only consent. A restart that
would end running work says what first.

.. note:: TODO: the update toast step by step. Screenshot needed: ``paperboat-launcher-update-light.webp``.
