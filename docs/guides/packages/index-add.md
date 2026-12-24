# Add an index

An index is a list of packages that Paperboat can install by name. Paperboat Lab's own index is always there. If your group, course or company publishes packages, it can keep an index too, and you add it once.

An index is a folder on a drive you all reach, or a Git repository.

## Add it

```text
$ paperboat index add lab ~/lab-index
added index lab
$ paperboat index list
INDEX         FROM                                             PACKAGES
paperboatlab  https://github.com/paperboatlab/paperboat-index  6         the platform's
lab           /home/mei/lab-index                              1         yours
```

`lab` is the name you give it. In place of the folder you can write the address of a repository. The packages of the index are now in the Launcher under **Packages › Available**.

If the publisher signs the index, they give you a public key. Add it with `--key`, and Paperboat refuses everything that isn't signed with it:

```sh
paperboat index add lab https://github.com/mei/lab-index.git --key "ssh-ed25519 AAAA…"
```

## Keep it fresh

Paperboat reads a folder as it is. Of a repository it keeps a copy, and fetches it again when the copy is older than an hour. `paperboat index update` fetches all of them now, and so does **Update index** on the Packages page.

## Remove it

`paperboat index remove lab` takes the index off your list. The packages you installed from it stay.

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *not an index* | The folder has no `index.toml`. [[develop/package-index\|An index]] shows what belongs in one |
| *offline: using the cache from …* | The index couldn't be fetched, and Paperboat uses the copy it has. Nothing to do; it tries again later |

## See also

- **Topics:** [[guides/packages/install|Install a Paperboat package]]
- **Concepts:** [[concepts/packages|Packages and indexes]]
- **For developers:** [[develop/package-index|Package indexes]], [[develop/package-signing|Sign an index]]
