Writing a station
=================

A station is a Simplicial project: a program (C++, Python or Julia) that serves blocks and station
objects, and a descriptor that sets them up. This page will take one from ``paperboat new`` to a
packed ``.pst``; the reference is Simplicial's `Stations <https://paperboatlab.org/apps/simplicial/stations.html>`_ page and its
Tutorials.

The commands
------------

From Simplicial's ``commands.toml`` (once Simplicial is installed):
``paperboat new <name> --cpp|--python|--julia`` (a station that passes check), ``build <station>``
(C++), ``deps install <station>`` (Python, Julia), ``check <station> [--fast]`` (manifest, catalog,
smoke and golden), ``run <station>`` (build if needed, start, open in Simplicial), ``pack <station>``
(a portable ``.pst``), ``station list`` and ``station uninstall``.

``station.toml`` and ``descriptor.toml``
----------------------------------------

From ``simplicial/engine/tests``'s stations: ``station.toml``'s ``[station]`` has ``format`` (0),
``name``, ``version``, ``engine`` (``">=0.1"``), ``language`` (``cpp``, ``python``, ``julia``),
``run`` (the program), ``port`` and ``descriptor``; ``[run]`` has ``duration``; ``[test]`` has
``golden``. The descriptor: ``domain``, ``import`` (the toolkit packages, e.g. ``["base", "board"]``),
``[station]`` (``view``) and ``[graph]`` (``nodes``, ``edges``).

.. note:: Unconfirmed: the full key list; the reference is paperboat-legacy's ``descriptor.rst``
   until Simplicial has its own.

A C++ station
-------------

.. note:: TODO: ``Block``, ``StationObject``, the SDK header, building against it.

A Python or Julia station
-------------------------

.. note:: TODO: the runtime library, packages (``paperboat package add``), running in a container.

Checking and packing
--------------------

.. note:: TODO: what ``check`` verifies, the golden file, ``pack`` and opening a ``.pst``.
   Screenshot needed: ``simplicial-station-check-dark.webp`` (the terminal after ``check``).
