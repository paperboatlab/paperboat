# Troubleshooting

What goes wrong most often, and what to do. If Paperboat shows a message, look for its words in [[reference/messages/index|Messages]], or press **Learn more** on it.

## Installing and starting

| Problem | Cause and fix |
| --- | --- |
| A Mac says that the file is damaged or can't be opened | It comes from the internet and isn't registered with Apple. [[guides/install/macos\|Install on a Mac]] has the command that tells the Mac to trust it. |
| The package manager refuses the Linux packages | The system is older than [[reference/requirements\|required]]. |
| *paperboat: command not found* | The terminal was open before the installation. Open a new one. |
| An app asks for Node.js | Julix and Malachite need version 22.18 or newer. The message has the command that installs it. |
| The first run of Julia, Python or OpenModelica takes minutes | It is being downloaded, up to 1.7 GB on the disk. That happens once. **Runtimes** in the Launcher shows it. |
| *GitHub's limit for this address is used up* | Your network has asked GitHub too often in the last hour, perhaps together with other people. Try again at the time that the message names. |

## Apps and windows

| Problem | Cause and fix |
| --- | --- |
| An app opens on the wrong folder | A hub is in use in the Launcher, so apps open on that. Press **Close hub**, or choose another. |
| **Install**, **Update** and **Stop** are grey | You are connected to a remote hub. Choose **Close hub** to manage your own computer again. |
| An app doesn't react | Press **Restart** on its row under **Active sessions** in the Launcher. Your files are on the disk. What wasn't saved is lost. |
| It is still the old version after an update | The app was open. Close its windows and open it again. |
| *paperboatd … still runs the version before* | Something computes in it. Stop the sessions, or run `paperboat daemon stop`. |

## Code and runtimes

| Problem | Cause and fix |
| --- | --- |
| The app says that Julia, Python or OpenModelica runs *natively* | Neither Podman nor Docker was found, so the program on your computer is used. [[guides/install/linux\|Install Podman]] for the version that Paperboat knows. |
| A computation doesn't end | Choose **Interrupt** in the app, or on the page **Runtimes**. Your variables stay. |
| A script can't find a file | It may lie outside the folder that is open. The container sees only that folder. Copy the file there, or open the folder above. |
| On a Mac, a folder can't be used | Podman's machine sees your home folder only. Move the project there. |
| *…: the disk is full* or *…: this folder is read-only* | A file couldn't be written, for example the results of a run. The message names it. Make room on the disk, or save into another folder. |
| A plot from Python doesn't show | A Python cell returns text only. Save the figure to a file and put that into the note, or draw it in Julia with JulixPlot. |
| A C++ station can't be built | It needs Podman or Docker, which bring the compiler. |

## Packages

| Problem | Cause and fix |
| --- | --- |
| An install is refused | The package doesn't fit one that you have, and that one can't be updated for it. The message names both. Remove the other one, or update the app that it came with. |
| *… is running; try again when it is done* | Another window or terminal is changing packages. Wait for it. |
| *Finishing Simplicial's update* as an app opens | The last update of an app was cut short, and Paperboat is finishing it. Wait: the app opens when it is done. |
| *an install of … was cut short* | The computer went off, or a window was closed, while a package was installed. Install it again: what was half in is taken out first. |
| A block or an example of a package is gone | It was taken out in its app. **Repair** on the tab **Developer** of the **Packages** page [[guides/packages/repair\|puts it back]]. |
| A toolkit can't be installed: *CMake isn't here* | This toolkit is built on your computer. Install CMake and a C++ compiler. |
| Something still uses the old version | A session loaded it before the update. Restart the session in the app. |
| Blocks are missing after an update of Simplicial | A toolkit was built for the version before. Run `paperboat package doctor --fix`. |
| The index can't be reached | There is no network, or Git isn't installed. The list on your computer is used until then. |

## Hubs

| Problem | Cause and fix |
| --- | --- |
| There is nothing about hubs in an app | Malachite isn't installed. It brings the hubs. |
| *Can't find the folder* | The hub was moved in the file manager, or its disk isn't there. Press **Find folder…**, or tell Paperboat with `paperboat hub move`. |
| *No versions yet* | Malachite hasn't had the hub open, and it is Malachite that records the versions. |
| The list shows a *conflict copy* | Two computers changed a file while a cloud folder was catching up. Compare the two files, keep one, and put the other in the trash. |
| Others can't open a shared hub | The app is missing or too old on your computer. Install its newest version and share again. |
| Nobody reaches a hub that stays on a server | Type `paperboat share` on the server. It says whether the hub runs, and what Tailscale asks for where the hub uses it. [[guides/hubs/share-from-a-server#troubleshooting\|Share a hub from a server]] has the messages. |
| *The host hasn't let you run code in this hub.* | Ask the host for **Edit and run code**. [[guides/hubs/invite#what-a-guest-may-do\|What a guest may do]] |

## If nothing helps

Look at what the app wrote: **Logs** on its row under **Active sessions**, or `paperboat session logs`. For a report, press **Copy version info** under **About** in the Launcher, or add what `paperboat about` prints. **report an issue** in the same place leads to where we read it.

## See also

- **Topics:** [[guides/packages/repair|Repair packages]], [[guides/launcher/sessions|See and stop what runs]]
- **Reference:** [[reference/messages/index|Messages]], [[reference/requirements|System requirements]]
