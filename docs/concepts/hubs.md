# Hubs

A hub is the folder of one project, shared by all Paperboat apps. It adds a history to an ordinary folder, one trash for all apps, and a way to let other people in.

## What is in it

```text
Furuta Lab/
├── .paperboat/        what makes the folder a hub
├── arm-motor.md       a note
├── ArmMotor.mo        a model
├── design.jl          a script
├── speed.psf          a flow
├── data/
│   └── step.csv
└── stations/
    └── arm-motor.pst
```

Everything except `.paperboat` is yours: plain files, in the folders you like, that any other program can open. `.paperboat` holds the settings of the hub, its versions and its trash. The apps don't show it, and you never have to look inside.

## What it gives you

| | An ordinary folder | A hub |
| --- | --- | --- |
| Opens in | Julix, Articula and Simplicial | All four apps |
| Earlier versions | None | Of every file |
| Trash | One for each app, for 30 days | One for all apps, for as long as you decide |
| Other people | – | Can join in their browsers |
| Packages | Yours only | Can bring its own |

Links work across the whole hub. A note finds a script by its name, wherever in the hub it lies, and shows what the script computed.

## Its history

Malachite records the versions. While it has the hub open, it saves one when you press {kbd}`Ctrl S` or go to another note, when the files have been still for two minutes, and when it closes. What you change in Julix, Articula or Simplicial goes into the next of these versions, also when Malachite was closed at the time.

A version is the state of the whole hub at one moment. You can bring back one file from it, a folder, or everything. The versions are kept with Git, which stores only what changed, so a long history takes little space. Git comes with Paperboat on Linux; you don't need to know it.

This is also why the apps speak of hubs only when Malachite is installed. Without it they work in plain folders.

## One project, one hub

Put into a hub what belongs together. If two projects share one, going back in the history of the first takes the second along. If one project is spread over two, its notes can't show its scripts.

Data that you can always make again needn't be in the history. A hub leaves out the folder `out` and temporary files, and you can [[guides/hubs/settings#leave-files-out-of-the-history|leave out more]].

## Where a hub is

A hub is an ordinary folder at a place of your choice, `~/Documents/paperboat` unless you say otherwise. Paperboat recognises it by a mark in its settings, not by its place or name, so you may rename or move it.

Paperboat doesn't copy a hub to your other computers. A cloud folder can do that: when two computers changed the same file, the list of hubs tells you about the *conflict copy*. To work in one hub at the same time, share it instead, and the others open it in their browsers.

## See also

- **Topics:** [[guides/hubs/create|Make a hub]], [[guides/hubs/history|Go back to an earlier version]], [[guides/hubs/share|Share a hub]]
- **Examples:** [[tutorials/hub-with-history|Make a hub and go back in its history]]
- **Reference:** [[reference/formats#hub-toml|The file hub.toml]], [History and sealing in Malachite](pb:malachite/concepts/history-and-sealing)
