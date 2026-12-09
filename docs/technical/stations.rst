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

The station's module
--------------------

A C++ station's numbers are computed in its module, ``station.wasm``: its own C++ with the engine's run core, compiled
once to WebAssembly so every machine runs the same bytes (pb#300). ``paperboat module build <station> [--to <folder>]``
builds it from the station's sources as they are (``main.cpp`` and ``domain/``) in Paperboat's build image, the
``wasm-build`` runtime (wasi-sdk, CMake, Ninja and the engine's WebAssembly SDK, pulled on first use): an exec lease
with no network, as your user, that sees two host folders only: a copy of those sources, read-only, and the folder it
writes the module to. The copy is in Paperboat's own folder, so a station in a cloud (FUSE) folder builds the same way. ``station.wasm`` and ``station.wasm.json`` (its ABI, the build image and its
sources' hash, which ``pack`` checks) land in ``<station>/build-wasm/``, or ``--to``. ``--json`` prints ``module``,
``sha256``, ``abi``, ``build_image`` and ``sources``. It needs podman or docker, and no compiler or CMake on the host:
without a container backend it can use (none installed, or ``PAPERBOAT_BACKENDS`` naming none) it refuses and says
to install podman. Simplicial's ``pack`` builds a C++ station's missing or stale module through it, and refuses
without podman or docker rather than pack one without a module (simplicial#348); Articula's export to a ``.pst``
calls it too (articula#200). Both come with Simplicial 0.3.0, which needs
Paperboat 0.5.0, and Articula 0.2.0, which needs Paperboat 0.4.0. The build image is pinned by digest, ``paperboat-runtime-wasm-build:0.4.0-dev-r4`` (built
from Simplicial v0.4.0 at 23dbb33, amd64 and arm64, the same module bytes on both). Its SDK has
``paperboat_add_toolkit_plugin``, so a toolkit's release builds its WebAssembly host plugin, ``<name>.plugin.wasm``,
in it (simplicial#412; the parity gate builds simplicial's test plugin on both and compares). It carries the optional toolkits
control 0.3.0, optimization 0.1.1 and opencv 0.2.2 for a station's module (pb#392; the manifest's ``[toolkits]``),
each with its web part, which ``module build`` puts in the paperboat home for Simplicial's page (pb#452),
which ``module build`` links when a station names them, from Paperboat 0.5.0 (pb#431): it defines
``PAPERBOAT_HAS_<TOOLKIT>`` for each toolkit it links, the ones a named toolkit ``needs`` included, and refuses a
toolkit name Paperboat doesn't know, naming the ones it knows (pb#434). Its modules export station ABI 2,
the Station page's calls that ``paperboat-station`` serves a station through (W4, pb#301); Paperboat 0.4.0 pins
``0.3.0-dev-r1`` (Simplicial main at e4e68ba, ABI 1). Both compile a station's ``domain/*.c`` as C (simplicial#347);
the 0.2.0 image before them compiled only ``domain/*.cpp`` (pb#385). The build image is enabled from
Paperboat 0.4.0: in 0.3.1 the build image (``runtimes/wasm-build``) is not enabled yet (``enabled = false``: its image
wasn't published and pinned), so ``module build`` refuses there with *this Paperboat has no build image (wasm-build),
so it can't build a station's module yet*. A station's module, once
built, is compiled to machine code once per machine and kept in the precompile cache, ``<PAPERBOAT_HOME>/cache/modules/``
(`docs/runtime.md <https://github.com/paperboatlab/paperboat/blob/main/docs/runtime.md>`_, *The precompile cache*).
Paperboat 0.4.0 builds the module and has the engine it will run in, but no station host runs it: Simplicial 0.2.0's
Start builds the station natively. From Paperboat 0.5.0 the station host (W4, pb#301),
``paperboat-station --module <station.wasm> --descriptor <descriptor.toml>``, serves a station's Station page from
its module (``--run`` runs it headless), and Simplicial 0.3.0's ``run`` and ``open`` start a C++ station there. The
module sees its own station folder read-only and its ``output/`` read-write, and nothing else (pb#407).

The host is built on Simplicial's SDK (``scripts/station_host_sdk.sh`` pins it, at v0.4.1 from Paperboat 0.6.0), so
its messages are that Simplicial's. An older Simplicial's schema may refuse a newer key: 0.3.0's refuses the hello's
``server``, a toolkit's ``plugin`` and a log's ``msg``, and its ``paperboat check`` would fail every C++ station's
smoke test. So the host sends only what the app's own schema accepts. ``paperboat`` sets ``$PAPERBOAT_APP_DIR`` to
the app's folder when it runs an app's command (``paperboat check`` is Simplicial's) or session, and the host reads,
from that folder's ``share/paperboat/protocol/schema/paperboat-0.schema.json`` (a release) or ``protocol/schema/…``
(a checkout), the properties of each definition that takes no others, and gives them to Simplicial's
``core::set_schema_keys``. With no app named, or no schema there, every message is sent whole.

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
