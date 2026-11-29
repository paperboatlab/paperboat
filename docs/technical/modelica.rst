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

Modelica libraries are the ``omc`` runtime's packages:
``paperboat package add omc Modelica --project <dir>`` (into the project's package volume).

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
