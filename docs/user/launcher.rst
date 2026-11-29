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
  is installed), **Toolkits**, **Runtimes**, **Hubs** (once Malachite is installed) and **Console**.
  Alt 1 … Alt 6 go to them in that order; Ctrl \\ collapses or expands the rail.
- The rail's foot: **Commands** (Ctrl K, :doc:`commands`), **Settings** (Ctrl ,, :doc:`settings`)
  and **About**.
- ``paperboat launcher --page <page>`` opens the Launcher on a page; when it is already open, the open
  window goes there.

Apps
----

The apps of the registry as cards, and the sessions running now. **Open** starts an app if needed and
shows its page in a window of its own.

.. note:: TODO: installing, updating and removing an app from its card; what a session row shows.

Stations
--------

The station projects Simplicial can run (built-in and installed), each with its keys: run, check,
build, pack.

.. note:: Screenshot needed: ``paperboat-launcher-stations-light.webp``.

Toolkits
--------

Simplicial's toolkits: built in and optional. Installing one is Simplicial's ``toolkit install``,
offered once Simplicial is installed. A toolkit's detail shows its version, licence, blocks and README,
read from its repository.

.. note:: Screenshot needed: ``paperboat-launcher-toolkits-light.webp``.

Runtimes
--------

What ``paperboatd`` serves: the runtimes and where they can run (the backends), the chosen runtime's
instances (CPU and memory, logs, interrupt), a folder's packages, its image and the events.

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
