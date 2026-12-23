# Keep the trail in a note

Use this to keep the scripts, models, flows and results of a study next to what you wrote about them. You need Malachite and a hub.

> [!note] Picture: paperboat-keep-the-trail-result
> **Shows:** the finished note.
> **State:** the files of this page in the hub **Furuta Lab**; the note `arm-motor/arm-motor.md` open in Malachite, its script run, scrolled so that the script's card and the drawing of the flow are both in view.
> **Place:** here, at the top. Also in index.md, table *Featured examples*, column 3; workflows/index.md, the table of examples, column 3.
> **Crop:** 16:10, the whole window.
> **Alt:** A Malachite note with text, the card of a script with its result, and the drawing of a flow.
> **Caption:** One note with the script, the model, the flow and the measurement of the motor.

## Steps

1. Put the project's files in a hub ([Make a hub](../guides/hubs/create.md)). In the Launcher, on the Malachite card, press **Open**.
2. Press {kbd}`Ctrl N`, type a title for the study and press {kbd}`Enter`.
3. Below the title, write what you did and why.
4. On an empty line, type `![[`, choose a `.jl` or `.py` script and press {kbd}`Enter`. It shows as a run card.
5. In the same way, embed a `.mo` model (it shows its classes), a Simplicial flow or station (a drawing of its blocks), a `.csv` of results (a plot of its numbers) and a picture of a figure.
6. To link another note, type `[[`, part of its name and {kbd}`Enter`.
7. Press **Run** on the script's card. The script runs in the hub's session, in its own folder, and the result stays under the card.
8. Press {kbd}`Ctrl S`. This saves the note and records a version of the hub.

## What you see when it worked

The note draws each file with a key that opens it in its app. The hub's history keeps the versions of the note and the files.

## Variations

- **Go back:** see [Go back to an earlier version](../guides/hubs/history.md).
- **Share it:** share the hub with others ([Share a hub](../guides/hubs/share.md)).

## If it doesn't work

- A card says the name of an app: that file opens in its app and is not drawn in the note.
- A card runs in the hub's own Julia session, not Julix's: it has what the script defines, not what Julix's session holds.

## See also

- [Show results in a note](pb:malachite/guides/see-results/show-results-in-a-note)
- [Hubs](../concepts/hubs.md)
