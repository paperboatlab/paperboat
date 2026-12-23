# Screenshots

Every app and the Launcher can capture its own window, mark it up and copy or save it. A mark put on a part of the window stays with that part, so a screenshot can be taken again later with its marks in place. The steps are in [Take a screenshot](../guides/organise/screenshot.md).

> [!note] Picture: paperboat-screenshots-marks
> **Shows:** one picture with every kind of mark.
> **State:** the Julix window with the example 02 Notebook run; on it a number, a letter, an arrow, a box, a text, a focus, a redaction and a pen stroke, spread so that none covers another; saved, so that the result shows and not the annotate window.
> **Crop:** 16:10, the result.
> **Alt:** A picture of Julix with a number, a letter, an arrow, a box, a text, a dimmed surrounding, a blacked-out line and a pen stroke.
> **Caption:** Every kind of mark in one picture.

## Commands

In the **View** menu (**Launcher** in the Launcher) and the command search:

- **Screenshot and annotate…**: ask what to capture, capture, open the annotate window. **New…** there asks again.
- **Screenshot the window to the clipboard**: the window as it is, at its own size, without notifications or the pointer, as a PNG.
- **Retake the last screenshot**: capture again with the same choices and put each mark back on its part.

## The capture dialog

| Choice | Values |
| --- | --- |
| What | The window; A panel (picked on the frozen capture); A region (dragged on it) |
| Theme | Light, Dark, Light and dark (the window switches for a moment) |
| Size | The window's own; The docs' size, 1440 × 900 |
| Leave out | Toasts, the pointer and this dialog (on at first) |

{kbd}`Enter` captures, {kbd}`Esc` cancels. With **A panel** or **A region**, {kbd}`Enter` takes the whole window.

In a browser tab the browser asks to share the tab at each capture, and nothing leaves your computer. In a Paperboat window there is no prompt, and only that window is captured. If nothing could be captured, a dialog offers **Try again**, **Change the choices…** and **Close**.

## The annotate window

With both themes captured, **Light** and **Dark** switch between the two images. A click or a drag places a mark by hand. Hold {kbd}`Ctrl` ({kbd}`⌘` on a Mac) to see the part under the pointer and its name; a click then puts the mark on that part.

| Tool | Key | What it does |
| --- | --- | --- |
| Select | {kbd}`V` | Pick a mark to move or resize it; {kbd}`Del` deletes it |
| Focus | {kbd}`F` | Keep parts lit and dim the rest; drag for an area |
| Number | {kbd}`N` | Number a part |
| Letter | {kbd}`L` | Letter a part |
| Arrow | {kbd}`A` | Click the start, then the point |
| Box | {kbd}`B` | Box a part or an area |
| Text | {kbd}`T` | A callout beside a part |
| Redact | {kbd}`R` | Hide a part or an area |
| Crop | {kbd}`C` | Cut the image to a part or an area |
| Pen | {kbd}`P` | Draw freehand |
| Undo | {kbd}`Ctrl Z` | Take back the last change to the marks |

{kbd}`Esc` returns to Select. **Marks** lists each mark with what it is on, a callout's text, an optional **Legend** and **Delete**. The foot has **New…**, **Retake**, **Copy** ({kbd}`Ctrl C`), **Save…** ({kbd}`Ctrl S`) and **Close**.

## Retake

The live window is captured again and each mark goes back to its part. A mark whose part is gone waits, dashed, with **Put it on a part…**, **Keep it where it was** and **Delete**; **Save…** waits until none waits.

## Save

| Field | Meaning |
| --- | --- |
| Name | Letters, digits, `-`, `_`, `.`; starts as the app, the date and the time |
| Folder | `screenshots/` in the open folder or hub |
| Format | WebP or PNG |
| Themes | The ones captured |
| Scene | Save the scene beside the images, so it can be retaken (on at first) |

It writes `<name>-light` and `<name>-dark` images, one per theme taken, and `<name>.scene.toml`. A name already there asks **Replace** first; Malachite sends the old files to the hub's trash. **Save…** is greyed with no folder open, in an example and in the Launcher.

## The scene file

`<name>.scene.toml` is the screenshot as a recipe in the format of **Shots**, the tool the docs' screenshots are made with: the app, name, size (left out when 1440 × 900), themes, how to open the window and each mark with its part. Steps that set the window up first, such as opening a file, are not recorded; add them by hand. `shots run screenshots/<name>.scene.toml` takes the same screenshot again without a window on screen.

## See also

- [Take a screenshot](../guides/organise/screenshot.md)
- [Shortcuts](shortcuts.md)
