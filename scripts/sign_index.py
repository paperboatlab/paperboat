#!/usr/bin/env python3
"""usage: scripts/sign_index.py <index folder> <private key file> : sign a Paperboat index (pb#256)

Raises index.toml's `serial` (past the last one, at least the time), which the signature covers: paperboat refuses a
serial lower than one it has seen, so an old signed snapshot can't be replayed.

Writes SHA256SUMS (one "<sha256>  <path>" line for index.toml, for left.toml where there is one, and, in packages/ and packages-2/ (the folder a Paperboat
before 0.15.0 never reads) alike, each <name>/<version>.toml, each <name>/<version>/paperboat-package.toml (an entry a
Paperboat before 0.6.0 never reads) and each app's <name>/<version>/app.toml, sorted) and
SHA256SUMS.sig, made with `ssh-keygen -Y sign -n paperboat-index` and the Ed25519 key: what paperboat checks against
the key it has recorded for the index. A link anywhere in the index is refused. The index's CI runs this with its
INDEX_SIGNING_KEY secret; the tests with a throwaway key. Stdlib and OpenSSH only.
"""

import hashlib
import re
import subprocess
import sys
import time
from pathlib import Path


def files(root: Path) -> list[Path]:
    out = [root / "index.toml"]
    left = root / "left.toml"  # the packages that have left: paperboat names the one to install instead
    if left.exists() or left.is_symlink():
        out.append(left)
    trees = [root / t for t in ("packages", "packages-2")]
    for tree in trees:
        if tree.is_symlink():
            raise SystemExit(f"{tree} is a link: refused")
    for d in [d for tree in trees if tree.is_dir() for d in sorted(tree.iterdir())]:
        if d.is_symlink():
            raise SystemExit(f"{d} is a link: refused")
        if d.is_dir():
            out += sorted(p for p in d.iterdir() if p.suffix == ".toml")
            for v in sorted(p for p in d.iterdir() if p.is_dir() or p.is_symlink()):  # <version>/app.toml: an app's (P9)
                if v.is_symlink():
                    raise SystemExit(f"{v} is a link: refused")
                for f in ("paperboat-package.toml", "app.toml"):  # an entry 0.5.0 never reads (NB3); an app's app.toml
                    if (v / f).exists() or (v / f).is_symlink():
                        out.append(v / f)
    for p in out:
        if p.is_symlink():
            raise SystemExit(f"{p} is a link: refused")
    return out


def bump_serial(text: str, now: int) -> str:
    """index.toml with `serial` past its last one (and at least the time): paperboat refuses a signed index whose serial
    is lower than one it has seen, so an old signed snapshot can't be replayed."""
    old = re.search(r"^serial[ \t]*=[ \t]*(\d+)[ \t]*$", text, re.M)
    line = f"serial = {max(now, int(old.group(1)) + 1 if old else 0)}"
    if old:
        return text[: old.start()] + line + text[old.end():]
    head = re.search(r"^paperboat-index\s*=.*$", text, re.M)
    if not head:
        raise SystemExit("index.toml has no paperboat-index line")
    return text[: head.end()] + "\n" + line + text[head.end():]


assert bump_serial("paperboat-index = 1\nname = \"x\"\n", 5) == "paperboat-index = 1\nserial = 5\nname = \"x\"\n"
assert bump_serial("paperboat-index = 1\nserial = 9\n", 5) == "paperboat-index = 1\nserial = 10\n"


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__.split("\n")[0], file=sys.stderr)
        return 2
    root, key = Path(argv[0]), Path(argv[1])
    index = root / "index.toml"
    if index.is_symlink():
        raise SystemExit(f"{index} is a link: refused")
    index.write_text(bump_serial(index.read_text(), int(time.time())))
    lines = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(root).as_posix()}" for p in files(root)]
    sums = root / "SHA256SUMS"
    sums.write_text("\n".join(lines) + "\n")
    sig = root / "SHA256SUMS.sig"
    sig.unlink(missing_ok=True)
    subprocess.run(["ssh-keygen", "-q", "-Y", "sign", "-f", str(key), "-n", "paperboat-index", str(sums)], check=True)
    print(f"signed {len(lines)} files in {root}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
