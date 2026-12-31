# Sessions

A session is one app at work on one folder. Its window shows you the session; the session itself is a program that runs beside it and holds what you are doing. This page explains what lives in a session and what ends it.

## A window, a session, a runtime

![[diagrams/sessions-1.diagram.svg]]

*The window can come and go. The session keeps the folder, and Julia keeps the variables.*

When you open Julix on the folder `pendulum`, Paperboat starts a session with a name such as `julix-30473`. The number is its address on your computer. As soon as you run something, the session gets a Julia of its own. Two sessions never share one, so a variable that you set in one folder can't disturb another.

The session is a small web server on your computer, at `127.0.0.1`, which other computers can't reach. It answers the programs of your own user, and on Linux those of the administrator, `root`, too. Somebody else who is signed in on the same computer gets one sentence: the app belongs to another user of this computer.

Open the same folder in Julix again, and you get the session that is there, with everything in it. Open a second folder, and you have two.

You can see both halves in a terminal. The first command lists the sessions, the second what computes for them:

```text
$ paperboat session list
SESSION      APP    URL                      UP  FOLDER
julix-30473  julix  http://127.0.0.1:30473/  1m  /home/mei/pendulum
$ paperboat runtime ps
INSTANCE  RUNTIME       KIND    BACKEND  STATE    HELD BY                   UP
4a15-4    julia@1.11.9  kernel  podman   running  julix:/home/mei/pendulum  56s
```

*Kernel* is an older word for a language that waits for your code, and some menus use it.

## What ends when

| You | The session | Its Julia and your variables |
| --- | --- | --- |
| Close a file | Goes on | Stay |
| Restart Julia in the app | Goes on | Start afresh, without your variables |
| Go to another app in the same window | Goes on for ten minutes while the window is open, in Simplicial until a run there is done | Stay as long |
| Close the last window of the app | Ends | End |
| Press **Stop** in the Launcher, which closes its windows first | Ends | End |

With Simplicial, closing the last window also [[guides/launcher/sessions#close-the-last-window|ends every station that it started]]. A browser tab [[guides/launcher/sessions#close-the-last-window|doesn't end every app]].

A station that an app started belongs to its session. One that you started with `paperboat run` belongs to none, and goes on until you stop it. [[guides/launcher/stations#see-which-stations-run|The list **Running**]] shows both.

Your files are not part of the session. What you saved stays, whatever ends. For what isn't saved when you close a window, see [[reference/launcher#closing-an-app-with-unsaved-changes|Closing an app with unsaved changes]].

The ten minutes let you go back and forth between two apps without starting Julia each time. [[reference/settings|Settings]] has a value for them.

A computation that never ends doesn't take the app with it. Julia runs apart from the session, so you can interrupt or restart it while the window goes on working.

## See also

- **Topics:** [[guides/launcher/sessions|See and stop what runs]], [[guides/organise/switch-app|Switch to another app]]
- **Concepts:** [[concepts/runtimes|Runtimes and containers]], [The folder and its session in Julix](pb:julix/concepts/folder-and-session)
