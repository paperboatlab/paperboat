Writing the docs
================

How these manuals and every app's are written and published, for whoever fills them in. Read from
paperboatlab.github.io's ``build.py`` and ``docs/site``.

How they are published
----------------------

- Every repository's ``docs/`` is a Sphinx site of ``.rst`` files with an ``index.rst``; a repository
  with none is not built. This repository's is ``/paperboat/``, each app's ``/apps/<name>/``, each
  toolkit's ``/toolkits/<name>/``.
- paperboatlab.github.io's ``build.py`` builds the ``release`` branch, the newest ``v*`` tags and
  ``dev`` (or ``main``) of each, with one theme (``docs/_static``) and ``docs/site/build.py``, nightly
  and on a ``docs`` dispatch.
- Warnings are errors (``-W``): every page must be in a toctree, every link must resolve.
- ``docs/site/build.py`` copies only ``docs/``: never include a file from outside it.

Fixing the docs after a release
-------------------------------

The site's default docs come from the ``release`` branch: the latest release tag, plus docs fixes
for it. A fix for the released version is a pull request against ``release``, and lands on ``main``
too. Docs for what is on ``main`` but not released stay on ``main``, and no code goes on
``release``. At each release, ``release`` moves to the new tag. The routine is in paperboatlab.github.io's
`Release branches <https://github.com/paperboatlab/paperboatlab.github.io#release-branches-docs-fixes-after-a-release>`_.

``help.json``
-------------

The build writes ``help.json`` beside the HTML: one item per page (its text before the first section)
and one per section, in toctree order. An app's Help window searches the sites it picks. So a section
is what Help shows as one topic: give it a heading that reads as a question's answer.

Placeholders and screenshots
----------------------------

- A page not written yet: ``.. note:: Not written yet: …`` or ``.. note:: TODO: …``.
- A fact not yet confirmed from the code: ``.. note:: Unconfirmed: …``.
- A screenshot to take: ``.. note:: Screenshot needed: <app>-<what>-light.webp`` (and ``-dark``):
  WebP, as the site's app pages use. Put the files in ``docs/_images/`` and replace the note with an
  ``.. image::`` (a missing image is a warning, so the build fails until it is there).

.. note:: Unconfirmed: the window size for screenshots (the site's app pages use 1440x900).

Build it locally
----------------

.. code-block:: sh

   python3 ../paperboatlab.github.io/docs/site/build.py docs _build/docs --name paperboat
