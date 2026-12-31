# Versions and channels

Paperboat and each app have versions of their own. The *channel* says which of them you are offered: tested releases only, the next version early, or every night's state.

## The three channels

| Channel | You are offered | For |
| --- | --- | --- |
| **Release** | The newest release | Everybody. It is what you start with |
| **Beta** | The newest beta or release, whichever is newer | Trying the next version, and telling us what is wrong with it |
| **Dev** | The newest of all, with last night's state of each app | Following the development |

One choice holds for Paperboat and all apps.

A beta has a part after a hyphen, such as `2.4.0-beta.1`. Nightly versions also have the date in it.

## The rule

A channel offers its newest version, and only when that is newer than yours and runs with your Paperboat. Suppose the newest release is 2.3.0 and the newest beta is 2.4.0-beta.1:

| You have | On Release you are offered | On Beta you are offered |
| --- | --- | --- |
| 2.2.0 | 2.3.0 | 2.4.0-beta.1 |
| 2.3.0 | Nothing | 2.4.0-beta.1 |
| 2.4.0-beta.1 | Nothing, until 2.4.0 is out | Nothing |

The last row is the one that surprises. Changing back from **Beta** to **Release** doesn't take you back to 2.3.0. You keep what you have, and the next release that is newer brings you back among the releases. An update never makes anything older, because a program may not be able to read what a newer one has written.

## Paperboat itself on Dev

The apps are built every night from their latest state. Paperboat isn't. On **Dev** its check for updates names the latest change in its source code, and you build it from there yourself. [[develop/building|Build from source]] says how.

## See also

- **Topics:** [[guides/install/channel|Change the update channel]], [[guides/install/update|Update Paperboat and the apps]]
- **Reference:** [[release-notes|Release notes]]
