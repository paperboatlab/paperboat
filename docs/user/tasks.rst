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

Update Paperboat and the apps
-----------------------------

``paperboat update`` (``--check``, ``--install``) and ``paperboat app update <app>``; the Launcher asks
when an update is out (:doc:`launcher`).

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

Before anything is installed, it is checked with what you already have: one that would change the
version of a package you have is refused with the reason, and nothing changes. Python packages are
installed for you on this computer only, so another computer needs them added again (`Known limitations <install.html#known-limitations>`_).

``--project`` is gone: given to ``package`` or ``addon``, it fails and prints the same command without
it, to type instead.

.. note:: TODO: the steps in the Launcher.

.. _packages-from-before:

Packages a folder had from before
---------------------------------

Before 2026-12-06, a package could be added to one folder only. What a folder had then stays there and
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

See what is running, and stop it
--------------------------------

Launcher › Apps (sessions) and Runtimes (instances); ``paperboat session list``,
``paperboat session stop <session>``.

.. note:: TODO: the steps, and what stopping a runtime does to an open app.
