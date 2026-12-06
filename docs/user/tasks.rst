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
(Simplicial must be installed). In Simplicial: Run › Toolkits….

.. note:: TODO: the steps, and Restart station to bring its blocks in.

Add a package to a project
--------------------------

``paperboat package add <runtime> <package>`` adds it for you, in every folder, for each runtime with
packages (Julia, Python; ``omc`` for Modelica libraries); ``--project <dir>`` adds it to one project only.
Launcher › Runtimes shows a folder's packages. Python's aren't recorded in a project (`Known limitations <install.html#known-limitations>`_).

.. note:: TODO: the steps in the Launcher.

See what is running, and stop it
--------------------------------

Launcher › Apps (sessions) and Runtimes (instances); ``paperboat session list``,
``paperboat session stop <session>``.

.. note:: TODO: the steps, and what stopping a runtime does to an open app.
