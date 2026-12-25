# Take a screenshot

Every app, and the Launcher, can take a picture of its own window, for a report or a question to a colleague. You put numbers, arrows and boxes on it, copy it or save it, and take the same picture again later with the marks in place.

## Copy the window

For a picture without marks, press {kbd}`Ctrl K`, type `screenshot` and choose **Screenshot the window to the clipboard**. Paste it wherever you need it. The picture leaves out notifications and the pointer.

## Take a picture and mark it

Choose {menu}`View > Screenshot and annotate…`, or the same command after {kbd}`Ctrl K`. Say what you want and press **Capture**:

| Choice | What it decides |
| --- | --- |
| **What** | The window, one panel that you click, or a region that you draw |
| **Theme** | As the window is now, the other theme, or both, for a document with a light and a dark version |
| **Size** | The size of your window, or 1440 × 900 |
| **Leave out** | Notifications, the pointer and this dialog |

The picture opens in a window of its own.

> [!note] Picture: paperboat-screenshot-annotate-window
> **Shows:** the annotate window with a few marks.
> **State:** the hub **Furuta Lab** open in Julix with `design.jl` run; the window captured; a letter on the key that runs the script, a letter on the figure, and an arrow with a text at the curve of the controller. Letters, so that nobody takes them for the labels below.
> **Labels:** 1 the tools, 2 the list of marks, 3 Retake, 4 Copy, 5 Save…. The text of the page has these numbers: if the picture is left out, (1) to (5) go out of the text.
> **Crop:** the whole window.
> **Alt:** The annotate window with a picture of Julix, two letters and an arrow with a text.
> **Caption:** Two letters and an arrow with a few words are drawn on a picture of Julix.

Pick a tool (1) by its key or its letter, then click or drag on the picture:

| Tool | What it does |
| --- | --- |
| **Number** {kbd}`N`, **Letter** {kbd}`L` | Puts the next number or letter where you click |
| **Arrow** {kbd}`A` | Drag from the start to the point |
| **Text** {kbd}`T` | Writes a few words where you click |
| **Box** {kbd}`B` | Drag a frame around something |
| **Focus** {kbd}`F` | Dims everything outside the area you drag |
| **Redact** {kbd}`R` | Covers an area, such as a name |
| **Pen** {kbd}`P` | Draws by hand |
| **Crop** {kbd}`C` | Cuts the picture |

**Marks** at the right (2) lists what you have drawn. {kbd}`V` selects a mark, to move it or to delete it with {kbd}`Del`. {kbd}`Ctrl Z` takes back the last change.

Boxes, focus areas, redactions and the crop can hold on to a part of the window. Hold {kbd}`Ctrl` and point at the picture: the part under the pointer shows its outline, and a click takes it, with exact edges.

## Copy or save it

**Copy** (4), or {kbd}`Ctrl C`, puts the picture with its marks on the clipboard. **Save…** (5), or {kbd}`Ctrl S`, writes it into the folder `screenshots` of your project, as WebP or PNG. Beside it goes a small text file, the *scene*, which remembers the marks.

## Take it again

When the window has changed, choose **Retake the last screenshot** in the **View** menu, or press **Retake** (3) if the picture is still open. The window is captured anew with the same choices, and every mark that holds on to a part follows it, also when the part has moved. A mark whose part is gone waits with a dashed outline until you place it again.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| The browser asks what to share | In a browser tab a page may see itself only after you agree, each time. Choose this tab. |
| **Save…** is grey | No folder is open, or you are in an example or in the Launcher. **Copy** works there. |

## See also

- **Topics:** [[guides/organise/files|Manage files]], [Add pictures and files in Malachite](pb:malachite/guides/write/add-pictures-and-files)
- **Reference:** [[reference/screenshots|Screenshots]]
