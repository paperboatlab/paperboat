# See and stop what runs

A session is one app running on one folder. Each app you open starts one, and the table **Active sessions** on the **Apps** page lists them. It is the place to look when a window is lost, when an app doesn't answer, or before you shut the computer down.

![Two sessions, Simplicial and Julix, each with its address and the keys Open, Restart, Logs and Stop.](../../shots/paperboat-sessions-table-light.webp)

*One row for each app that is open.*

## Use the keys of a row

| Key | What it does |
| --- | --- |
| **Open** | Shows the app's window again |
| **Restart** | Ends the session and starts it on the same folder |
| **Logs** | Shows the last 200 lines the app wrote. Read them when an app fails without saying why |
| **Stop** | Ends the session with everything it started |

A station that you started with **Run** on the [[guides/launcher/stations|Stations page]] is a row too. It has no window, so there are only **Logs** and **Stop**.

**Stop all**, above the table, ends every session. Save your work first: a session that is stopped from here doesn't ask about unsaved files.

## See what computes

An app's window and the Julia, Python or OpenModelica that computes for it are two separate programs. That's why you can stop a long computation without closing the app. The key **Running runtimes** in the bar shows how many of them run on every page; press it for the list, and there **Interrupt** to stop a computation. The [[guides/launcher/runtimes|Runtimes page]] shows them with their use of processor and memory.

## Do it in a terminal

```text
$ paperboat session list
SESSION      APP    URL                      UP  FOLDER
julix-30473  julix  http://127.0.0.1:30473/  1m  /home/mei/pendulum
$ paperboat session stop julix-30473
stopped julix-30473
```

`paperboat session logs <session>` prints what the app writes and goes on as more comes; {kbd}`Ctrl C` ends it. `paperboat session stop --all` ends everything.

## Tips

- Turning a window into another app, with the [[guides/organise/switch-app|app switcher]], keeps the first app running for ten minutes, so that you can come back to it at once. **Active sessions** still lists it meanwhile.
- When you quit the Launcher, the app windows close and their sessions end. What happens to a change that isn't saved [[reference/launcher#closing-an-app-with-unsaved-changes|depends on the app]]. Closing only the Launcher's own window leaves the apps open. A station that you started with **Run** goes on in both cases, until you stop it.

## See also

- **Topics:** [[guides/launcher/runtimes|Manage runtimes]], [[guides/launcher/manage-apps|Manage apps]]
- **Concepts:** [[concepts/sessions|Sessions]]
- **Reference:** [[reference/launcher#apps|The Apps page]], [[troubleshooting|Troubleshooting]]
