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

To have it listed (``toolkit install <name>``, the Launcher's Packages page, its docs at
``/toolkits/<name>/``):

1. Add a ``[[toolkits]]`` entry to this repository's ``toolkits.toml`` (:doc:`config`): ``name``,
   ``kind = "optional"``, ``repo``, ``description``, and ``needs`` and ``blocks`` as they apply.
   ``scripts/check_toolkits.py`` prints the ``blocks`` it ships. It is the only registry.
   Each release adds its tag's commit under ``[toolkits.commits]``: Simplicial installs only a
   pinned tag (the check names the tags not pinned yet).
2. Give the repository ``engine/toolkit/<name>/docs/index.rst``: the site builds a page per block
   from the catalog, with each block's ``doc.rst`` as its prose.

Each pinned release is also a free Paperboat package, ``paperboat package install <name>``
(:doc:`packages`). ``scripts/index_from_toolkits.py`` writes the index entries from
``toolkits.toml``, so a toolkit is registered in one place.
