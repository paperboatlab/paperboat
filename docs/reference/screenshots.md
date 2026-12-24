# Screenshots

The windows, tools and files of **Screenshot and annotate…**, which every app and the Launcher have. [[guides/organise/screenshot|Take a screenshot]] goes through the steps.

> [!note] Picture: paperboat-screenshots-marks
> **Shows:** one picture with every kind of mark.
> **State:** the Julix window with the example 02 Notebook run; on it a number, a letter, an arrow, a box, a text, a focus, a redaction and a pen stroke, spread so that none covers another; saved, so that the result shows and not the annotate window.
> **Crop:** 16:10, the result.
> **Alt:** A picture of Julix with a number, a letter, an arrow, a box, a text, a dimmed surrounding, a blacked-out line and a pen stroke.
> **Caption:** Every kind of mark in one picture.

## The commands

In the menu **View** of an app, and in the search ({kbd}`Ctrl K`) everywhere:

| Command | What it does |
| --- | --- |
| **Screenshot and annotate…** | Asks what to take, takes it, and opens it for marks |
| **Screenshot the window to the clipboard** | Copies the window as it is, as a PNG, without a question |
| **Retake the last screenshot** | Takes the last one again and puts the marks back |

## What to take

| Choice | Values | At first |
| --- | --- | --- |
| **What** | **The window**; **A panel**, which you click; **A region**, which you drag | The window |
| **Theme** | **Light**, **Dark**, **Light and dark** | The one that shows |
| **Size** | The size of the window, or 1440 × 900 | The window's |
| **Leave out** | Notifications, the pointer and this dialog | On |

For the other theme or the other size, the window changes for a moment and then changes back.

An app in a Paperboat window takes only itself, never the rest of the screen. In a browser tab, the browser asks you each time whether the page may see itself. The picture stays on your computer in both cases.

## The tools

| Tool | Key | How | Can hold on to a part |
| --- | --- | --- | --- |
| **Select** | {kbd}`V` | Click a mark. Drag it to move it, or drag its handles | |
| **Focus** | {kbd}`F` | Drag an area. The rest is dimmed | Yes |
| **Number** | {kbd}`N` | Click. The next number is used | |
| **Letter** | {kbd}`L` | Click. The next letter is used | |
| **Arrow** | {kbd}`A` | Drag from the start to the point. {kbd}`Shift` keeps to steps of 45° | |
| **Box** | {kbd}`B` | Drag a frame | Yes |
| **Text** | {kbd}`T` | Click, then type | |
| **Redact** | {kbd}`R` | Drag an area. What is in it can't be brought back from the picture | Yes |
| **Crop** | {kbd}`C` | Drag what should stay | Yes |
| **Pen** | {kbd}`P` | Draw. Its colour and its size are beside the tools | |

A mark that holds on to a part of the window follows it when you retake. To make one, hold {kbd}`Ctrl` ({kbd}`⌘` on a Mac): the part under the pointer gets an outline, and a click takes it. With the keyboard, the arrow keys choose a part and {kbd}`Enter` takes it.

**Marks** at the right lists them all, each with a field for a legend. {kbd}`Del` removes the chosen one, and {kbd}`Ctrl Z` takes back the last change.

## The keys below

| Key | What it does |
| --- | --- |
| **New…** | Starts over with other choices |
| **Retake** | Takes the window again, with the same choices and marks |
| **Copy** {kbd}`Ctrl C` | Puts the picture on the clipboard, as a PNG |
| **Save…** {kbd}`Ctrl S` | Writes files, as below |
| **Close** | Closes. If marks are neither saved nor copied, you are asked first |

After a retake, a mark whose part is gone waits with a dashed outline. In the list it has **Put it on a part…**, **Keep it where it was** and **Delete**, and **Save…** is grey until none waits.

## What Save writes

The files go into the folder `screenshots` of the open folder or hub:

| File | What it is |
| --- | --- |
| `<name>-light.webp`, `<name>-dark.webp` | The picture in each theme that was taken. PNG is the other format |
| `<name>.scene.toml` | The *scene*, if you leave its switch on |

The name begins as the app and the time, such as `julix-2026-12-24-2115`. It may have letters, digits, `-`, `_` and `.`. If files of that name are there, you are asked before they are replaced.

The scene describes the picture as text: the app, the size, the themes, and each mark with the part it holds on to. `shots run`, the tool that the pictures of this guide are made with, reads it and takes the same picture without a window on the screen. What you did before the picture, such as opening a file, isn't in it. You can add that by hand.

## See also

- **Topics:** [[guides/organise/screenshot|Take a screenshot]]
- **Reference:** [[reference/shortcuts|Keyboard shortcuts]]
