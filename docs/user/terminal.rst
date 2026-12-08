The terminal
============

Everything the Launcher does, the ``paperboat`` command does in a terminal, with the same words: the
Launcher's commands *are* these commands. Run with no arguments, it opens the terminal UI. This page
covers both, for users who prefer a terminal.

Commands
--------

``paperboat help`` lists every command, ``paperboat help <command>`` one in detail; the list is on
:doc:`commands`. ``--json`` asks for JSON, for scripts.

.. note:: Unconfirmed: which commands print JSON with ``--json`` (it is accepted by every command;
   ``app open``, ``session list`` and ``example list`` use it).

The terminal UI
---------------

The mark and a welcome panel, a transcript of what ran, a prompt that completes the command's words,
and a status line. A command is typed as ``/`` and its words (``/app install malachite``);
``/clear`` clears the transcript and ``/quit`` leaves. It needs Node.js 22 or newer; without it,
``paperboat`` prints its commands instead.

While ``paperboatd`` runs, a package change made anywhere else (the Launcher, another terminal, an
app) prints one line in the transcript, as the Launcher's bell keeps it. A refusal says why in the
resolver's own words::

   ✓ control 0.3.1 installed · 4 add-ons · from the Launcher
   ✗ robotics-lab can't be installed · RigidBodyDynamics needs StaticArrays 2; you have 1.9 (from control) · nothing was changed · from the terminal

A package command typed while another one changes packages is refused with the one that runs
(``paperboat package update qa-crayons is running; try again when it is done``): run it again when that
one is done (:ref:`one-writer-at-a-time`).

The terminal UI never starts ``paperboatd`` for this. When one starts after it (``/app open``, a
runtime, another terminal), it follows it from the next command it runs.

Packages
--------

``/packages`` opens the Launcher's Packages page as a full-screen view: the same tabs (Installed,
Available, Updates, Waiting, Developer), the list on the left and the chosen package on the right.
Installed lists *your apps* (the packages that bring an app), *installed by you*, then *comes with your apps*: a package an app brings is marked
``with`` the app and can't be updated or removed on its own. One key for each action:

==============  ===========================================================================
``↑`` ``↓``     choose
``Tab``         the next tab (``Shift Tab``: the one before)
``/``           search the indexes (Available); ``Enter`` ends the search, ``Esc`` clears it
``i``           install the chosen package
``u`` ``r``     update it, remove it (not for a package that comes with an app)
``o``           open its first example (not installed yet: install it, then open)
``c``           copy its first example into the folder the terminal UI runs in
``f``           Developer: repair (``package doctor --fix``)
``d``           a refusal in full, wrapped above the keys (``d`` or ``Esc`` closes it)
``?``           these keys, in the detail's place (``?`` again closes them)
``Esc``         back to the prompt
==============  ===========================================================================

Each is the CLI's own line (``paperboat package install control``), so a refusal comes back in its
words. The line above the keys has the resolver's words, as the Launcher's toast does, not the
CLI's progress lines before them; ``d`` shows everything the command said. A terminal draws no icons: a package's own icon shows in
the Launcher only.

.. note:: Screenshot needed: ``paperboat-tui-dark.webp``: the terminal UI after ``/app list``.
