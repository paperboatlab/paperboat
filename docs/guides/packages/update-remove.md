# Update and remove packages

Paperboat looks for newer versions in the indexes and shows them on the **Packages** page. It installs them when you say so, and takes the newest version that your Paperboat and your apps take. A newer one that waits for one of the two is named, with what gets it, such as *Lab hello 0.2.0 needs Paperboat 0.30.0: update Paperboat first*, and isn't offered. Where it waits for an app, the package's page offers to update the app. Apps that are open take up the change; the table below says how.

## Update

1. Open **Packages** in the Launcher, then the tab **Updates**.
2. Press **Update all**, or choose one package and press **Update to …** on its page.

**Update index**, at the bottom of the page, looks again now. A package that you installed from a repository or a folder is updated from there. One from a `.pbpkg` file isn't, because Paperboat can't know where a newer file is. Remove the package, and install the newer file.

```text
$ paperboat package update
modelica-standard-library 4.0.0 is the newest
lab-tools 0.1.0: a .pbpkg doesn't update · for a new file: paperboat package …
```

## A package that has left its index

When another package takes the place of one, the old one leaves the index. Your copy keeps working, and gets no more updates. `paperboat package update` and `paperboat package doctor` say since when and name the package to install instead, and the page of the old one in the Launcher says the same:

```text
$ paperboat package update step-tools
step-tools left its index on 2026-12-31: install step-kit instead
```

Nothing moves over by itself. Install the package that the sentence names, then remove the old one.

## Remove

Open **Installed**, choose the package and press **Remove**. In a terminal it is `paperboat package remove lab-tools`. Everything that the package brought goes with it. Your own files stay, also those that used it. If the package lives in a hub, its folder there stays too.

A package with the tag *with* and the name of an app belongs to that app. It has no **Remove** and no **Update**, because the app brings the version it was tested with.

## What open apps do

| App | A package was added | A package was updated or removed |
| --- | --- | --- |
| Julix, Malachite | A Julia script can say `using` at once, a Python cell `import` | The session keeps the old version until you restart it. The notification offers that |
| Articula | The library shows in the Library | A newer version is loaded at once. A removed library stays until Articula restarts |
| Simplicial | Its blocks are there the next time a station starts | A running station keeps its blocks. The notification offers **Restart station** |

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| Something still uses the old version | A session that was running keeps it. Restart the session in the app |
| *an update of … is running; try again when it is done* | Another window or terminal is changing packages. Wait for it |
| *… is installed · paperboat package remove … first* | You are installing a file or a folder whose package you have in another version. Remove that one first, or let **Update** do it when the package came from a folder |
| A part of a package stopped working after an app was updated | It doesn't take the new version of the app yet. It comes back with a version of the package that does: look on the tab **Updates** |
| The list says it is *offline* | The index couldn't be fetched, and the copy on this computer is shown. **Update index** tries again |

## See also

- **Topics:** [[guides/packages/repair|Repair packages]], [[guides/install/update|Update Paperboat and the apps]], [Stop a run or restart Julia](pb:julix/guides/run/stop-or-restart)
- **Reference:** [[reference/packages|Packages]]
