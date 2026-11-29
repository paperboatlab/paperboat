Writing an app for the platform
===============================

What an app needs to install, start and open like the others: an entry in ``apps.toml``, a release
archive, a server that takes ``--port``, optional commands, and docs the site builds. This page will
walk through adding one.

The steps
---------

From ``apps.toml``'s comments and ``docs/apps.md``:

1. A ``[[apps]]`` entry in ``apps.toml`` (:doc:`config`): the next free home port, the runtimes
   it pulls, its ``launch``.
2. A release carrying ``<name>-<version>.tar.gz`` with one top folder; during development,
   ``paperboat app install <name> --from <folder>`` links a checkout.
3. A server: ``<launch> [<folder>] --port <port>``, run in the folder, ready when it listens on
   ``127.0.0.1:<port>`` (`docs/apps.md <https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md>`_).
4. Optionally a ``commands.toml`` with ``cli``: its words join ``paperboat``'s, the Launcher's and
   the TUI's.
5. Its manual in its repository's ``docs/`` (``index.rst``): the site builds it at
   ``/apps/<name>/`` and its ``help.json`` (:doc:`docs`). The site's app page needs
   ``pages/<name>.toml`` in paperboatlab.github.io.

.. note:: TODO: the page: ``@paperboatlab/ui``, the shell (``window.paperboatShell``), Help, examples.
