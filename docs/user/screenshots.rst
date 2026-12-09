.. _screenshots:

Take and annotate a screenshot
==============================

Every Paperboat app, and the Launcher, can take a screenshot of its own window, mark it up (numbers, arrows, boxes,
callouts, hidden parts) and copy it or save it into the open folder. The marks are put on the window's parts, not on
pixels, so the same screenshot can be taken again later with its marks where they belong. This page is the same for
every app; each app's manual says only what differs there (:doc:`apps/index`).

.. note:: Comes with the next releases: Paperboat 0.6.0 (the Launcher), and the releases after Julix 0.3.0,
   Malachite 0.3.0, Simplicial 0.3.0 and Articula 0.4.0. The released versions don't have it yet.

The commands
------------

In the **View** menu (in the Launcher, under **Launcher**) and in the command search (:kbd:`Ctrl K`, type
*screen*):

**Screenshot and annotate…** (:kbd:`Alt S`; :kbd:`Option S` on a Mac)
   Asks what to capture, captures it, and opens the annotate window. Once you have captured, :kbd:`Alt S` skips the
   question and captures again with the same choices; **New…** in the annotate window asks again.
**Screenshot the window to the clipboard**
   The window as it is, in the theme it shows, at its own size, without toasts or the pointer, straight to the
   clipboard as a PNG. No dialog and no annotate window.
**Retake the last screenshot**
   Captures again with the last choices and puts each mark back on its part (see `Retake`_). Greyed until you have
   taken one: *Take a screenshot first (Alt S)*.

With the **Helix** editor keys (**Settings › Editor › Keys**), :kbd:`Alt S` in a code editor stays Helix's own key: run the
command from :kbd:`Ctrl K`, or press :kbd:`Alt S` with the focus outside the editor.

The capture dialog
------------------

**Screenshot and annotate…** first asks four things; **Capture** (:kbd:`Enter`) takes it, **Cancel** (:kbd:`Esc`)
doesn't:

**What**
   **The window**; **A panel**: one part of it, picked on the frozen capture; or **A region**: a rectangle dragged on
   it.
**Theme**
   **Light**, **Dark** or **Light and dark**; the one the window shows is marked *(as it is)*. For a theme the window
   isn't showing, it switches for a moment, then back. **Light and dark** gives one image of each from one capture.
**Size**
   **The window's** own size (*The window's, 1600 × 1000*, say), or **The docs'**, 1440 × 900, the size the docs'
   screenshots are taken at: the window is resized for the capture, then back.
**Leave out**
   Toasts, the pointer and this dialog (on at first).

**A panel** and **A region** show the frozen window: the part under the pointer lights up with its name, and a click
takes it; a drag takes a region; :kbd:`Enter` takes the whole window; :kbd:`Esc` cancels.

The browser asks first
~~~~~~~~~~~~~~~~~~~~~~

An app open in your browser can see its own tab only after you allow it, so **the browser asks you to share the tab
at each capture**, the clipboard one and **Retake** included: no page can skip that. One allow covers both themes.
Nothing leaves your computer: the capture goes only into the annotate window.

If you don't allow it, or nothing could be captured, a dialog says so, with **Try again** (the browser asks again),
**Change the choices…** and **Close**. A capture with no prompt at all is Shots' (`The scene file`_).

In a Paperboat window the Launcher opened, and in the Launcher itself, there is no prompt: the capture is given that
window only, never another window or the screen.

The annotate window
-------------------

The capture opens in a window over the dimmed app: its head names the app and the size, with **Light** and **Dark**
to switch between the two images when both were taken. On the capture, the part under the pointer shows a dashed ring
and its name; a click puts the mark on that part.

The tools, each with its key (the keys work while the focus is in the window, not in a text field):

.. list-table::
   :header-rows: 1
   :widths: 20 15 65

   * - Tool
     - Key
     - What it does
   * - **Select**
     - :kbd:`V`
     - Pick a mark to edit it; :kbd:`Del` deletes the one picked
   * - **Focus**
     - :kbd:`F`
     - Click a part to keep it lit and dim the rest (more clicks add parts); drag for an area
   * - **Number**
     - :kbd:`N`
     - Click a part to number it; the number goes on the nearest corner
   * - **Letter**
     - :kbd:`L`
     - Click a part to letter it
   * - **Arrow**
     - :kbd:`A`
     - Click where the arrow starts, then where it points
   * - **Box**
     - :kbd:`B`
     - Click a part to box it; drag for an area
   * - **Text**
     - :kbd:`T`
     - Click a part to put a callout beside it
   * - **Redact**
     - :kbd:`R`
     - Click a part to hide it; drag for an area
   * - **Crop**
     - :kbd:`C`
     - Click a part to cut the image to it; drag for an area
   * - **Undo**
     - :kbd:`Ctrl Z`
     - Takes back the last change to the marks

:kbd:`Esc` goes back to **Select**. Beside the capture, **Marks** lists each mark with what it is on (its part, or
its place when you dragged an area), a text field for a callout's text, an optional **Legend**, and **Delete**.

At the foot:

**New…**
   Another screenshot, asking the choices again.
**Retake**
   See `Retake`_.
**Copy** (:kbd:`Ctrl C`)
   Puts the image shown (its theme) with its marks on the clipboard as a PNG.
**Save…** (:kbd:`Ctrl S`)
   Saves the images and the scene file into the open folder (`Save`_).
**Close**
   Closes the window; **Retake the last screenshot** still has it.

Retake
~~~~~~

**Retake** captures the live window again, with the same choices, and puts each mark back onto its part, wherever the
part is now. A notification says how it went: *Retaken. Every mark found its part.*, or how many are gone. A mark whose
part is gone waits, dashed, where it was, and the list says why, with **Put it on a part…**, **Keep it where it was**
and **Delete**. **Save…** waits until no mark waits.

Save
~~~~

**Save…** asks:

**Name**
   The screenshot's name: letters, digits, ``-``, ``_`` and ``.``. It starts as the app and the time,
   ``julix-2026-12-09-1405``.
**Folder**
   Where it goes: ``screenshots/`` in the open folder (or hub).
**Format**
   **WebP** or **PNG**.
**Scene**
   **Save the scene beside it, so it can be retaken** (on at first).

and lists what it **Writes**, then writes into ``screenshots/`` in the open folder:

- ``<name>-light.webp`` and ``<name>-dark.webp``: one image per theme taken, with its marks (``.png`` for PNG);
- ``<name>.scene.toml``: the scene file.

A notification says *Saved 3 files in screenshots/*. A name already there is replaced.

**Save…** is greyed, saying why, when there is nowhere to save: with no folder open (*Open a folder to save into*), in
an example (it is read-only: copy it first), and always in the Launcher, which has no folder. **Copy** works in all of
them.

The scene file
--------------

``<name>.scene.toml`` is the screenshot as a recipe, in the format of **Shots**, the tool the docs' screenshots are
made with: the app, the name, the size (left out when it is 1440 × 900), the themes, how to open the window (the app,
on the folder the file is saved in) and each mark with the part it is on. Steps that set the window up before the
capture (open a file, run a cell) aren't recorded: add them to the file by hand.

With Shots, ``shots run screenshots/<name>.scene.toml`` takes the same screenshot again, headless: it opens the app,
does the steps, captures at the scene's size in both themes with no prompt, and puts the marks on their parts. So a
screenshot saved today can be taken again after the app changes, and an agent can make screenshots without a window.
The docs' and the website's screenshots still come only from Shots.

In each app
-----------

The same everywhere, but for where Save writes and what it does there:

- **Julix**, **Articula**: into ``screenshots/`` of the open folder or hub.
- **Malachite**: into ``screenshots/`` of the hub; saving a name again sends the old files to the hub's trash, from
  where they can be brought back.
- **Simplicial**: into ``screenshots/`` of the open folder or hub; the saved files don't go into **Open recent**.

Each app's manual has the details: `Julix <https://paperboatlab.org/apps/julix/>`_,
`Malachite <https://paperboatlab.org/apps/malachite/>`_, `Simplicial <https://paperboatlab.org/apps/simplicial/>`_
and `Articula <https://paperboatlab.org/apps/articula/>`_.

In the Launcher
---------------

The same three commands, in the Launcher's command search with the same key. The capture shares only the Launcher's
own window, with no browser prompt. There is no folder, so **Save…** is always greyed: **Copy** puts the image on the
clipboard.
