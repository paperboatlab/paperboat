APIs and protocols
==================

The interfaces a program can use: the daemon's control socket, the runtime protocol, what an app
server is told and can ask, the CLI's JSON output, and Simplicial's ``paperboat/0``. Each is specified
in its own file; this page says which to read for what, and will carry worked examples.

``paperboat-control/0``: the daemon
-----------------------------------

One JSON object per line over a Unix socket (``<runtime dir>/control.sock``, mode 0600):
``{"id", "op", "args"}`` in, ``{"id", "ok", "result" | "error"}`` out, and events after
``subscribe``. Operations include ``hello``, ``backends``, ``runtimes.list``, ``pull``,
``acquire``, ``release``, ``ps``, ``stats``, ``interrupt``, ``logs``, ``volumes``, ``prune`` and
``packages.status``; the CLI reports a package change with ``packages.changed`` and
``packages.failed``, which reach every subscriber as events of the same name (:doc:`packages`).
The spec: `docs/control.md <https://github.com/paperboatlab/paperboat/blob/main/docs/control.md>`_.

.. note:: TODO: a worked example: acquire a Julia session, run one line, release it.

``paperboat-runtime/0``: a runtime
----------------------------------

Length-prefixed JSON frames on ``$PAPERBOAT_IPC/runtime.sock`` between an app and a runtime, in
**session** mode (a live namespace: Malachite, Julix) or **station** mode (domain objects: Simplicial).
The spec: `docs/runtime.md <https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md>`_; the Python library is
``runtimes/python/lib/paperboat_runtime``.

.. note:: TODO: a worked example of a client in Python.

Results files: ``.pbr``
-----------------------

The Paperboat container and its ``results`` kind: a zip of plain text with one manifest. The specs:
`docs/pbr/ <https://github.com/paperboatlab/paperboat/blob/main/docs/pbr/container.md>`_, with the
fixtures every library is held to. In Python, ``paperboat.results`` and ``paperboat.pbr``, in every
session: :doc:`results`.

App servers
-----------

What ``paperboat`` tells an app's server when it starts one (``<launch> [<folder>] --port <port>``,
``PAPERBOAT_EXAMPLE``, and ``PAPERBOAT_FROM`` and ``PAPERBOAT_USES`` for package changes) and what the
server can ask back. The spec:
`docs/apps.md <https://github.com/paperboatlab/paperboat/blob/main/docs/apps.md>`_. Writing an app: :doc:`apps`.

The CLI as an API
-----------------

Every command is in ``src/cli/commands.toml``; ``--json`` asks for JSON (:doc:`../user/terminal`).
``@paperboat/client`` (``packages/client``) is the TypeScript client the Launcher and the TUI use.

.. note:: TODO: the JSON shape of each command that has one.

Simplicial: ``paperboat/0``
---------------------------

The engine speaks ``paperboat/0`` to its page: JSON over WebSocket. See Simplicial's
`Technical Manual <https://paperboatlab.org/apps/simplicial/technical_manual.html>`_.
