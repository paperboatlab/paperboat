Install, channels and known limitations
=======================================

How to install Paperboat on each system, the update channels (Release, Beta, Dev) and what each
gets, and what does not work yet. This page is written under
`paperboat#84 <https://github.com/paperboatlab/paperboat/issues/84>`_; until then the
`download page <https://paperboatlab.org/download/>`_ has the packages.

.. note:: Not written yet: paperboat#84.

Install
-------

.. note:: TODO (paperboat#84): the Launcher and the ``paperboat`` CLI per target (Linux packages,
   macOS, Windows), what the first start pulls (runtimes, on first use), and Podman or Docker.

.. note:: Screenshot needed: ``paperboat-download-light.webp`` (and ``-dark``): the download page.

Update channels
---------------

Facts from the code (``paperboat channel``, the Launcher's Settings › Launcher):

- **Release**: tested versions (the default). **Beta**: the next version early. **Dev**: every
  change on main.
- ``paperboat channel [release|beta|dev]`` shows or sets it; it is kept in
  ``<PAPERBOAT_HOME>/config.toml`` as ``channel``.

.. note:: TODO (paperboat#84): what moving between channels does to installed apps.

Known limitations
-----------------

.. note:: TODO (paperboat#84): the list, per system and per app.
