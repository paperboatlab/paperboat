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
| **Stop** | Closes the app's window, then ends the session with everything it started |

A station that you started with **Run** on the [[guides/launcher/stations|Stations page]] is a row too. It has no window, so there are only **Logs** and **Stop**.

The **Stations** page shows more in its list [[guides/launcher/stations#see-which-stations-run|Running]]: under each app the stations that it started, and also the stations that somebody started in a terminal. **Stop** there ends one station alone.

**Stop all**, above the table, ends every session.

**Stop** and **Stop all** first close the windows of the app, one at a time, as their own close button does. A window with a change that isn't saved, or one that is still working, [[reference/launcher#closing-an-app-with-unsaved-changes|asks about it]], and with **Cancel** or **Keep open** that window and its session stay. An app then has up to 15 seconds to finish a file that it is writing.

## Close the last window

Closing the last window of an app ends its session. Simplicial also ends every station that it started, its [scratchpad](pb:simplicial/concepts/flows-and-stations) among them, within half a minute, and asks first when something still runs. A reload, a connection that is lost for a moment and a computer that sleeps end nothing. After a crash of the app, nothing that it started is left running either.

A browser tab, which is what you get where the Launcher isn't installed, isn't the same for every app. Simplicial ends about 20 seconds after you close its last tab. Another app can go on: end its session with `paperboat session stop`.

A station that you started with **Run** on the Stations page, or with `paperboat run` in a terminal, goes on until you stop it. A window on a [[concepts/hubs|hub]] that somebody shares is different too: closing it ends nothing there.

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

`paperboat session logs <session>` prints what the app writes and goes on as more comes; {kbd}`Ctrl C` ends it. In the Console it prints the last lines and ends. `paperboat session stop --all` ends every session.

The list has the stations too, each under its session, with a name such as `station-51302`. `paperboat session stop station-51302` ends that station alone, and its app goes on. A station that you started with `paperboat run` isn't a session, so `--all` leaves it.

A session that is stopped in a terminal or in the [[guides/launcher/console|Console]] ends without a question, and so does one that you have open in a browser tab. After 3 seconds the command says what it waits for, such as *paperboat: waiting for Malachite to finish writing*.

## Tips

- Turning a window into another app, with the [[guides/organise/switch-app|app switcher]], keeps the first app running for ten minutes while the window stays open, so that you can come back to it at once. **Active sessions** still lists it meanwhile. In Simplicial, a run of a saved flow that still goes there isn't cut off: the app stays until the run is done. Closing the window ends the first app at once, unless another window has gone on from it.
- When you quit the Launcher, the app windows close and their sessions end. A change that isn't saved [[reference/launcher#closing-an-app-with-unsaved-changes|is asked about]] first. Closing only the Launcher's own window leaves the apps open. A station that you started with **Run** goes on in both cases, until you stop it.

## See also

- **Topics:** [[guides/launcher/runtimes|Manage runtimes]], [[guides/launcher/manage-apps|Manage apps]]
- **Concepts:** [[concepts/sessions|Sessions]]
- **Reference:** [[reference/launcher#apps|The Apps page]], [[troubleshooting|Troubleshooting]]
