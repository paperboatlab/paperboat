# Keep the trail in a note

Use this to keep the scripts, models, flows and results of a study next to what you wrote about them. You need Malachite and a hub.

## Steps

1. Put the project's files in a hub, or make the folder a hub in Malachite.
2. In Malachite, make a note for the study.
3. Write what you did and why.
4. On an empty line, type `![[` and choose a script. It shows as a run card.
5. Embed the model (`.mo`), the flow or station, a `.csv` of results and a figure the same way.
6. Link related notes with `[[`.
7. Press **Run** on the script's card to redo the calculation where you describe it.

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
