Custom toolkits
===============

A toolkit is a package of blocks (and station objects) for Simplicial, written in C++ and built as a
plugin against Simplicial's SDK. This page covers writing one, installing it from your own repository
or folder, and registering it so the Launcher lists it and the docs site builds its pages.

Layout
------

From ``simplicial/engine/toolkit/README.md``: a package is ``src/<package>/`` with a ``toolkit.toml``
manifest (``name``) and one folder per block, ``<block>/<block>.cpp``, with optional ``icon.hpp``,
``doc.rst`` (its page's prose) and ``web/``; a package's ``blocks.toml`` can define blocks without
C++. An optional toolkit is its own repository (``simplicial-toolkit-<name>``) with the toolkit in
``engine/toolkit/<name>/`` and its docs in ``engine/toolkit/<name>/docs/``.

.. note:: TODO: a minimal toolkit with one block, its CMake, and the SDK calls.

Install your own
----------------

``paperboat toolkit install <toolkit>[@<version>] | <git url> | <folder>`` builds and installs it
(into ``<PAPERBOAT_HOME>/toolkits/<name>``); ``toolkit update``, ``toolkit uninstall`` and
``toolkit blocks <toolkit>`` (the blocks it adds) go with it. Simplicial's Run › Toolkits… does the
same; **Restart station** brings the blocks in. A toolkit installed from a URL or a folder needs no
registry entry.

Register it
-----------

To have it listed (``toolkit install <name>``, the Launcher's Toolkits page, its docs at
``/toolkits/<name>/``):

1. Add a ``[[toolkits]]`` entry to **Simplicial's** ``toolkits.toml``: ``name``, ``repo``,
   ``description``, ``optional = true``, ``engine``, and ``requires``, ``prefix``, ``blocks`` as
   they apply. The docs site reads this file.
2. Add one to **this repository's** ``toolkits.toml``: ``name``, ``kind = "optional"``, ``repo``,
   ``description``, ``needs``. ``paperboat toolkit list`` and the Launcher read this one.
3. Give the repository ``engine/toolkit/<name>/docs/index.rst``: the site builds a page per block
   from the catalog, with each block's ``doc.rst`` as its prose.

.. note:: Unconfirmed: the two registries' formats differ (:doc:`config`); check which the release
   keeps before writing this up as final.
