Keyboard shortcuts
==================

Every Paperboat app gives a key one meaning: the same key does the same thing in every app. This
page lists the keys every app shares and the ones only some apps have. Each app's **Settings ›
Shortcuts** lists every key that app binds (Ctrl /, or Help › Keyboard shortcuts). Ctrl is ⌘ on a Mac.

.. note:: Copied from the shortcut registry (``UI kit and design system/files/rebrand/shortcuts.toml`` in the design hub); check it again
   before the release. A key marked *being decided* has two meanings or two keys today.

.. note:: Screenshot needed: ``paperboat-settings-shortcuts-light.webp`` (and ``-dark``): Settings ›
   Shortcuts in the Launcher.

In every app
------------

.. list-table::
   :header-rows: 1

   * - Keys
     - What it does
   * - ``Ctrl N``
     - New (a flow, a script, a note, a model)
   * - ``Ctrl O``
     - Open file…
   * - ``Ctrl Shift O``
     - Open folder…
   * - ``Ctrl S``
     - Save
   * - ``Ctrl Shift S``
     - Save as…
   * - ``Ctrl W``
     - Close file
   * - ``Ctrl ,``
     - Settings…
   * - ``Ctrl Z``
     - Undo
   * - ``Ctrl Shift Z``
     - Redo
   * - ``Ctrl X``
     - Cut
   * - ``Ctrl C``
     - Copy
   * - ``Ctrl V``
     - Paste
   * - ``Ctrl A``
     - Select all
   * - ``Ctrl F``
     - Find… (in the open file or view)
   * - ``Ctrl K``
     - Command search (Search … in Malachite: the hub and the commands)
   * - ``Alt 1``
     - The app's first page (Alt 1 … Alt 6: its pages in rail order)
   * - ``Ctrl B``
     - Show or hide the left panel (Files; Simplicial's Library; Articula's Files and library)
   * - ``Ctrl Alt B``
     - Show or hide the right panel (Links; Variables; Source and Simulate)
   * - ``Ctrl J``
     - Show or hide the bottom panel *(being decided)*
   * - ``Ctrl \``
     - Collapse or expand the rail
   * - :kbd:`Alt S`
     - Screenshot and annotate… (Option S on a Mac; with Helix keys, in a code editor, Helix keeps it: use Ctrl K).
       In the Launcher too, from Paperboat 0.6.0: :doc:`screenshots`
   * - ``Esc``
     - Cancel the run (Simplicial); everywhere else: close the topmost dialog, menu or search
   * - ``F1``
     - Docs: on a panel, page or dialog, its page in the Interface reference; on the word or block
       under the cursor where the app can, its docs; elsewhere, the manual
   * - ``Ctrl /``
     - Keyboard shortcuts (opens Settings › Shortcuts); in an editor or on selected blocks: Comment or uncomment

In some apps
------------

.. list-table::
   :header-rows: 1

   * - Keys
     - Apps
     - What it does
   * - Ctrl \`
     - Simplicial
     - Show or hide the Console *(being decided)*
   * - ``Ctrl Alt F``
     - Julix
     - Show or hide the Figure panel
   * - ``Ctrl Shift F``
     - Julix, Articula, Simplicial
     - Focus mode: every panel collapses, and comes back as it was
   * - ``Alt M``
     - Simplicial
     - Next view mode
   * - ``Alt V``
     - Articula
     - Interface sheet
   * - ``Ctrl E``
     - Articula
     - Export… (the Export dialog, on the kind used last: a station, a linear station, A, B, C, D, an FMU…)
   * - ``Ctrl 0``
     - Simplicial, Articula, Malachite
     - Back to the usual size: Zoom to fit (a canvas); the note text at its usual size (Malachite)
   * - ``Ctrl =``
     - Malachite
     - Bigger note text (the editor and the Read view; the interface keeps its size)
   * - ``Ctrl -``
     - Malachite
     - Smaller note text
   * - ``Ctrl R``
     - Simplicial, Articula
     - Run (Simplicial's flow; Articula's Simulate)
   * - ``F5``
     - Julix
     - Run the file; Continue while a debug run waits
   * - ``Ctrl F5``
     - Julix
     - Start debugging
   * - ``Shift F5``
     - Julix
     - Stop debugging
   * - ``F6``
     - Julix
     - Pause debugging
   * - ``F9``
     - Julix
     - Toggle a breakpoint (in the editor)
   * - ``F10``
     - Julix
     - Step over
   * - ``F11``
     - Julix
     - Step into
   * - ``Shift F11``
     - Julix
     - Step out
   * - ``Ctrl Enter``
     - Julix, Malachite
     - Run the cell (in the editor); Open to the side (in a file tree) (in the editor (Julix); the file tree (Malachite))
   * - ``Shift Enter``
     - Julix
     - Run the line or selection (in the editor)
   * - ``Ctrl Shift Y``
     - Simplicial
     - Bypass the selected blocks (in the canvas)
   * - ``Del``
     - Simplicial, Julix, Malachite, Articula
     - Delete the selection (blocks); Move to trash (a file tree row) (in the canvas; the file tree)
   * - ``F2``
     - Julix, Malachite
     - Rename… (in the file tree)
   * - ``Enter``
     - Julix, Malachite
     - Open (in the file tree)
   * - ``Left``
     - Simplicial, Julix, Malachite, Articula
     - Close the folder, or go up a level (in the file tree; from Julix 0.4.2, Malachite 0.6.3, Simplicial 0.5.2,
       Articula 0.5.3)
   * - ``Backspace``
     - Simplicial, Julix, Malachite, Articula
     - Go up a level; it never deletes: only ``Del`` moves a row to the trash (in the file tree; from Julix 0.4.2,
       Malachite 0.6.3, Simplicial 0.5.2, Articula 0.5.3)
