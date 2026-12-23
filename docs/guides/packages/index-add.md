# Add an index

An index is a list of packages: a folder or a git repository. Add one to find packages from another publisher.

## Steps

1. In a terminal, run `paperboat index add <name> <folder>|<git url>`.
2. If the publisher signs it, add `--key <ssh-ed25519 public key>`.
3. Run `paperboat index update <name>`.

## What you see when it worked

`paperboat index list` shows it, and its packages appear in **Available**.

## Variations

- **Remove it.** `paperboat index remove <name>`.
- **Refresh.** `paperboat index update` fetches all indexes again. A copy older than an hour is fetched again by itself.

## If it doesn't work

`index <name>: offline: using the cache from <time>` means the fetch failed and the copy is used.

## See also

- [Packages and indexes](../../concepts/packages.md)
