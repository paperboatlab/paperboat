# Sign an index

A signature proves two things to everybody who uses your index: that its entries come from you, and that nobody has put an older state of it in their way. Without one, people trust the repository that the index is in, and the checksums in each entry.

## Make a key and sign

Any Ed25519 key of SSH will do:

```sh
ssh-keygen -t ed25519 -f index-key -N ""
scripts/sign_index.py ~/lab-index index-key
```

`scripts/sign_index.py` is in Paperboat's repository. It writes two files into the index:

| File | What it has |
| --- | --- |
| `SHA256SUMS` | The checksum of `index.toml`, of `left.toml` and of every entry |
| `SHA256SUMS.sig` | The signature of that file |

It also raises `serial` in `index.toml`. Sign again after every change, best in the CI of the repository, where only it has the private key.

Then give people the public key. They add the index with it:

```sh
paperboat index add lab https://git.example.org/lab-index.git --key "ssh-ed25519 AAAA…"
```

You can write the key into `index.toml` as well, as `key` under `[signing]`. Whoever adds the index without `--key` then trusts that key from the first time on.

## What Paperboat checks

| If | Then |
| --- | --- |
| The signature doesn't fit the key, or `index.toml` doesn't fit the signature | The whole index is refused |
| An entry isn't in `SHA256SUMS`, or has another checksum | The entry is left out, with a warning |
| `index.toml` names a key, but none is recorded for this index | The index is refused. It is never read unchecked |
| A key was given for an index that isn't signed | The index is refused |
| `serial` is lower than the highest one seen, or missing | The index is refused, because it is an old copy or a repeated one |

A key is exactly one `ssh-ed25519` key on one line. A comment after it is dropped.

`index remove` forgets the key and the highest serial.

## The index of Paperboat Lab

Its key comes with Paperboat, in `indexes.toml`, and its CI signs every change. To change the key, a release of Paperboat with the new one has to be out before the index is signed with it. Otherwise every Paperboat refuses the index. `check_index.py --platform` keeps the two in this order.

## See also

- **Reference:** [[develop/package-index|Package indexes]]
- **Topics:** [[guides/packages/index-add|Add an index]]
