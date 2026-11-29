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

.. note:: Screenshot needed: ``paperboat-tui-dark.webp``: the terminal UI after ``/app list``.
