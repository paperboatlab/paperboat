# Sign an index

A signed index proves that its entries come from its publisher and that nobody has put an older copy in their place.

## Signed indexes

A signed index has two more files:

- `SHA256SUMS`: one `<sha256>  <path>` line for `index.toml` and every entry;
- `SHA256SUMS.sig`: `ssh-keygen -Y sign -n paperboat-index` over it with an Ed25519 key (`scripts/sign_index.py <index> <private key>`; paperboatlab's index is signed by its CI).

Paperboat checks it with `ssh-keygen -Y verify` against the key recorded for the index:

- paperboatlab's index: in the platform's `indexes.toml`, which ships with Paperboat;
- yours: `index add <name> <source> --key "ssh-ed25519 AAAA…"`. Or, the first time it is added, the key the index declares in its `index.toml` (`[signing] key`), trusted from then on.

What is checked:

- A signature that doesn't verify, or an `index.toml` that doesn't match it, refuses the whole index.
- An entry that isn't listed, or doesn't match its line, is skipped and said.
- An index that declares `[signing]` but has no key recorded here is refused, never read unchecked.
- A key given for an index that isn't signed is refused.
- A key, wherever it comes from (`--key`, `[signing] key`, `indexes.toml`), must be exactly one `ssh-ed25519` key. A `.pub` comment after it, on the same line, is allowed and dropped, and the key is recorded and used bare. Anything else refuses the index, a second key after a newline say. `check_index.py --platform` reads it the same way.
- `index.toml`'s `serial` (`sign_index.py` raises it at every signing, to at least the time) must not be lower than the highest this Paperboat has seen for the index (`<PAPERBOAT_HOME>/index-serials.toml`): an older signed snapshot, replayed to take a version back or bring a removed package back, is refused. A signed index without a serial is refused. The record is written under its own lock (`index-serials.toml.lock`) and only goes up; a read whose serial can't be recorded still reads the index and says so. `index remove` forgets it.

**Turning signing on for paperboatlab's index** goes in this order, or every Paperboat without the key refuses the platform's index:

1. The public key goes in the platform's `indexes.toml` (`key = "ssh-ed25519 AAAA…"`), and a Paperboat release ships it (0.2.8). paperboat-index's `main` must already be signed by then (its CI signs every push once `INDEX_SIGNING_KEY` is set): a Paperboat with the key refuses an index with no signature.
2. Only then does paperboat-index's `index.toml` declare it (`[signing] key`) and its CI sign with `INDEX_SIGNING_KEY`. Its CI refuses `[signing]` while the latest paperboat release doesn't carry that key.

An unsigned index is trusted as its git repository and the pinned sources (a commit, a SHA-256) in every entry.

## See also

- [[develop/index|Develop for Paperboat]]
