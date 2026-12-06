Writing your own Modelica models
================================

Articula edits Modelica ``.mo`` files through OpenModelica's ``omc``, which runs as Paperboat's
``omc`` runtime in a container. This page will cover writing a ``.mo`` by hand or in Articula,
adding Modelica libraries to a project, and exporting a model as a station for Simplicial. The
reference is Articula's manual: `The workbench <https://paperboatlab.org/apps/articula/workbench.html>`_,
`OpenModelica <https://paperboatlab.org/apps/articula/omc.html>`_ and
`Export and import <https://paperboatlab.org/apps/articula/export.html>`_.

A model file
------------

Articula keeps every ``.mo`` OMEdit-compatible (every edit goes through ``omc``).

.. note:: TODO: a small model, written by hand, opened in Articula. Screenshot needed:
   ``articula-model-text-light.webp``.

Libraries
---------

Modelica libraries are the ``omc`` runtime's packages (the ``modelica-library`` kind):

- ``paperboat addon add modelica-library Modelica`` (or ``package add omc Modelica``): for you, in
  every folder (pb#257), the only way since 2026-12-06. It goes into omc's user volume, and every
  session finds it with ``loadModel(Modelica)``. A library a folder had from before stays in that
  folder and comes first there; ``package doctor --fix`` installs it for you.
- ``paperboat package list omc``: what you have.
- ``addon remove`` takes out the version that was added (the one new in the list after the add,
  recorded in ``installed.toml``), never every installed version of the library. If the add put in
  nothing new (that version was there already), the remove leaves it.

**Natively** (omc on the host, no container) every lease keeps the host's ``HOME``, so both the user
scope is the host user's own ``~/.openmodelica/libraries``, the folder OMEdit uses too; ``package list
omc`` lists that one folder. Removing the recorded
version only is what keeps a version you installed yourself there.

.. note:: TODO: other libraries, versions, and loading your own.

The ``omc`` runtime
-------------------

Session mode only (``docs/runtime.md``): ``eval``'s code is one omc expression, calls run one at a
time, ``interrupt`` ends the session, and the working directory is ``/`` (``cd("/work/out")`` before a
build).

Export a station
----------------

Ctrl E in Articula (a station, a linear station, A B C D, an FMU).

.. note:: TODO: from a model to a station in Simplicial, step by step.
