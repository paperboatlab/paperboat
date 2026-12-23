# Versions and channels

Paperboat and every app follow one rule: each channel offers its newest version, and only when it is newer than yours. Changing channel never moves you back.

| Channel | Offers |
| --- | --- |
| Release | The newest release, tested versions only. It is the default |
| Beta | The newest of beta and release: the next version early |
| Dev | The newest of nightly, beta and release |

A version with a `-` part, such as `1.2.0-beta.1`, is a beta. Each app's repository builds its main branch every night for **Dev**. Paperboat itself has no nightly: on Dev the update check names the newest commit of its main branch, and you build it from source.

## Why it works this way

One rule for all, so the cards, the command line and the update check agree.

## What it means in practice

After going back to Release you keep the newer version you have until a release passes it.

## See also

- [Change the update channel](../guides/install/channel.md)
