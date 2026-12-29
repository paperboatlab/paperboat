# What goes from app to app

Every app saves ordinary files in the folder or hub you work in, and the others read them. A few things also go over while the apps run. Look up here what fits together. The three examples in [[workflows/index|Work across apps]] show most of it at work.

## Models

| From | To | What goes over | Shown in |
| --- | --- | --- | --- |
| Articula | Simplicial | A model as a *station*, a finished program that a flow drives (`.pst`) | [Export a station](pb:articula/guides/share/export-a-station) |
| Articula | Julix | The same station, run from a script | [Simulate a station](pb:julix/guides/run/simulate-a-station) |
| Articula | Julix, Malachite | The linear model, four matrices as a `.jl` or `.py` file | [Export a linear model](pb:articula/guides/share/export-a-linear-model) |
| Simplicial | Julix | A flow (`.psf`), run from a script, for example with a hundred gains | [Run a flow on a station](pb:julix/guides/run/run-a-flow) |

## Values and signals

| From | To | What goes over | Shown in |
| --- | --- | --- | --- |
| Julix | Simplicial | The variables of the open session, under **From Julix** | [Use variables](pb:simplicial/guides/write/use-variables) |
| Julix | Articula | Parameters or a gain, as a small `.toml` file | [Import parameters and data](pb:articula/guides/share/import-data) |
| Simplicial | Julix | The signals of a run, with times and units, as a results file (`.pbr`) | [Save results](pb:julix/guides/share/save-results) |
| Julix | Simplicial | Signals that a flow plays back, as a results file | [Record and play back signals](pb:simplicial/guides/see-results/record-and-play-signals) |
| Articula | Every app | The results of a simulation, as a `.csv` file | [Export results](pb:articula/guides/share/export-results) |

A results file can also come from a `.csv` file or from OpenModelica: [[guides/terminal/check-results|Work with results files]].

## Notes and cells

Malachite brings the files of all apps into one note. Type `![[`, and the name of the file:

| File | What the note shows |
| --- | --- |
| A script, `.jl` or `.py` | A card that runs it, with what it printed and drew |
| A model, `.mo` | Its name, description and parts |
| A flow, `.psf`, or a station, `.pst` | The blocks and wires, or what the station holds |
| Data, `.csv` | A plot |

A *cell* is a piece of Julia or Python in the note itself. The cells and script cards of a hub share one session for each language, so a cell goes on with what a script computed. It reads what the other apps wrote by its path, such as `data/step.csv`. [[workflows/keep-the-trail|Keep the trail in a note]] does both, and [Embeds](pb:malachite/reference/embeds) lists every kind of file.

That session belongs to the notes. It doesn't know the variables you have in Julix, and Julix doesn't know those of the note.

## What all apps share

| What | Where it is explained |
| --- | --- |
| The folder or hub, with its files, trash and versions | [[concepts/hubs\|Hubs]] |
| Packages, once installed | [[concepts/packages\|Packages]] |
| Julia, Python and OpenModelica | [[concepts/runtimes\|Runtimes and containers]] |
| Settings such as the theme and the size of the text | [[reference/settings\|Settings]] |

To look at another app's file, click it in **Files**: a preview opens, with a key that takes you to its app. {kbd}`Alt A` goes to another app on the same folder. [[guides/organise/switch-app|Switch to another app]] has the rest.

## See also

- **Examples:** [[workflows/model-to-flow|Run a model from Articula in a flow]], [[workflows/controller-in-julix|Design a controller in Julix]], [[workflows/keep-the-trail|Keep the trail in a note]]
- **Reference:** [[reference/formats|File formats]]
- **The apps:** [Simplicial](pb:simplicial/with-other-apps), [Articula](pb:articula/with-other-apps), [Julix](pb:julix/with-other-apps), [Malachite](pb:malachite/with-other-apps)
