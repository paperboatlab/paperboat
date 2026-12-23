# Troubleshooting

A symptom, its cause and the fix. What a message says is in [Messages](reference/messages/index.md).

| Symptom | Cause | Fix |
| --- | --- | --- |
| The Mac says a file is damaged or cannot be opened | The download is quarantined; the files are not notarized | [Clear the quarantine](guides/install/macos.md) |
| The package manager refuses the Linux packages | The system is older than [required](reference/requirements.md) | Use a supported release |
| `app open` asks for Node.js | Julix and Malachite need Node.js 22.18 or newer | Run the command it names |
| "can't be reached" or "git is not installed" for an index | No git, or no network | Install git; `paperboat index update` |
| A runtime runs natively | No container engine was found | Install podman or docker |
| A runtime refuses a folder on a Mac | The folder is not shared with podman's machine | Follow the message; keep work in your home folder |
| Building or packing a C++ station refuses | It needs podman or docker | Install one |
| A command says another is running | One command changes packages at a time | Run it again when the other ends |
| `paperboat` says `paperboatd` runs the version before | Something still runs in it | Stop sessions, or `paperboat daemon stop` |
| A package install is refused | It would change a package you have | Read the reason; remove or replace the other |
| A matplotlib or plotly figure does not show | Python figures are not shown | Use a Julia cell with JulixPlot |
| An old version of a Julia or Python package still runs | The session loaded it before the update | Restart the session |
| A toolkit does not load after an app update | It was built for the old version | `paperboat package doctor --fix` |
| The same, for a toolkit installed with Paperboat 0.5.0 | Its record has no app version, so neither the update nor doctor sees it | Remove its package and install it again |
| A hub says *Can't find the folder* | The folder moved | **Find folder…** |
| The Hubs window or **Connect to a hub…** is missing | Malachite is not installed | Install Malachite |
| Install, stop and update are off | A remote hub is in use | **Disconnect (use this machine)** |
| Julix is not shared by `paperboat share` | Its version has no sharing | Update Julix |

## See also

- [Repair packages](guides/packages/repair.md)
- [Messages of the command line](reference/messages/cli.md)
