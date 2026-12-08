How Paperboat fits together
===========================

The pieces of the platform and what talks to what: the ``paperboat`` CLI and its command registry,
the Launcher and the terminal UI over the same client, ``paperboatd`` and its runtimes, and the
apps' servers. The authoritative map is `ARCHITECTURE.md <https://github.com/paperboatlab/paperboat/blob/main/ARCHITECTURE.md>`_; this page is its
reader's guide.

.. note:: Diagram needed: ``paperboat-architecture-light.svg`` (and ``-dark``): CLI, Launcher,
   TUI, paperboatd, runtimes, app servers, and the protocol on each arrow.

The parts
---------

- ``paperboat`` (``src/cli``): every command is an entry of ``src/cli/commands.toml``, embedded
  at build time; each installed app adds its own (:doc:`config`). Its refusals are its message
  catalogue, ``src/cli/messages.toml``, embedded the same way and said by id
  (``src/cli/said.hpp``): ``--json`` prints the id as ``msg`` beside ``error``, and the client
  reads it off its own stderr line in text mode (``PAPERBOAT_SAY_ID``), so the Launcher's toast
  of a failed command has Learn more on the message's page. ``npm run docs:export -w
  @paperboat/launcher`` writes the catalogue to ``docs/export/paperboat/``.
- The Launcher (``apps/launcher``, Electron) and the terminal UI (``apps/cli``, Ink) run the CLI's
  own words through ``@paperboat/client`` (``packages/client``); neither has logic of its own.
  The Launcher's own words (its toasts) are its catalogue, ``apps/launcher/src/messages.ts``; its
  help ids (``src/docs.ts``), keys and messages are exported to ``docs/export/launcher/`` by
  ``npm run docs:export -w @paperboat/launcher``, and CI checks that they are current.
- ``paperboatd`` (``src/daemon``, ``src/lib``): leases runtimes on a backend (Podman, Docker, or
  natively) and speaks ``paperboat-control/0``.
- The runtimes (``runtimes/<name>/runtime.toml`` and ``lib/``): Julia, Python and OpenModelica,
  speaking ``paperboat-runtime/0``.
- The apps: each a server started by ``paperboat app open``, its page in a Paperboat window.

.. note:: TODO: lifecycles (a lease, a session, an app window), from ARCHITECTURE.md.

Where things live
-----------------

``<PAPERBOAT_HOME>`` (``$PAPERBOAT_HOME``, else ``$XDG_DATA_HOME/paperboat``, else
``~/.local/share/paperboat``; on Windows ``%LOCALAPPDATA%\paperboat``): ``config.toml``,
``apps/<app>`` and ``apps/<app>.toml``, ``toolkits/<name>``, ``cache/`` (from ``src/lib/paths.cpp`` and
``src/cli/main.cpp``). The runtime directory
(``$PAPERBOAT_RUNTIME_DIR``, else ``$XDG_RUNTIME_DIR/paperboat``, else ``<tmp>/paperboat-<uid>``; on Windows ``<PAPERBOAT_HOME>/run``)
holds ``control.sock`` and ``sessions/<app>-<port>.log``.
