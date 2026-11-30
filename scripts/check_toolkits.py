#!/usr/bin/env python3
"""usage: scripts/check_toolkits.py [toolkits.toml] : each optional toolkit's `blocks` is what its repository ships

A toolkit's blocks are its folders src/<package>/<block>/<block>.cpp and the types a package's blocks.toml
defines (as `paperboat toolkit info` reads them), less the types Simplicial has built in: a flow missing one
of those never asks for the toolkit. Clones Simplicial ($SIMPLICIAL_REF, default main) and each toolkit's
`repo` (default branch), so the registry can't drift from them. Exits 1 and prints the right list on a mismatch.
"""

import os
import subprocess
import sys
import tempfile
import tomllib
from pathlib import Path


def clone(url: str, dest: Path, ref: str | None = None) -> Path:
    subprocess.run(["git", "clone", "-q", "--depth", "1", *(["--branch", ref] if ref else []), url, str(dest)], check=True)
    return dest


def blocks(src: Path) -> set[str]:
    """src/<package>/<block>/<block>.cpp, and src/<package>/blocks.toml's [[blocks]] types."""
    out = {d.name for d in src.glob("*/*") if (d / f"{d.name}.cpp").is_file()}
    for f in src.glob("*/blocks.toml"):
        out |= {b["type"] for b in tomllib.loads(f.read_text()).get("blocks", []) if "type" in b}
    return out


def main() -> int:
    registry = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "toolkits.toml")
    entries = tomllib.loads(registry.read_text())["toolkits"]
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        simplicial = clone("https://github.com/paperboatlab/simplicial.git", Path(tmp) / "simplicial", os.environ.get("SIMPLICIAL_REF", "main"))
        builtin = blocks(simplicial / "engine/toolkit/src")
        for e in entries:
            if e.get("kind") != "optional":
                continue
            repo = clone(e["repo"], Path(tmp) / e["name"])
            want = sorted(blocks(repo / "engine/toolkit" / e["name"] / "src") - builtin)
            have = e.get("blocks", [])
            if sorted(have) == want:
                print(f"{e['name']}: {len(want)} blocks, as it ships")
                continue
            failed += 1
            print(f"{e['name']}: blocks differ from what it ships (less Simplicial's built-ins)", file=sys.stderr)
            if extra := sorted(set(have) - set(want)):
                print(f"  listed, but built in or not shipped: {', '.join(extra)}", file=sys.stderr)
            if missing := sorted(set(want) - set(have)):
                print(f"  shipped, not listed: {', '.join(missing)}", file=sys.stderr)
            print(f"  blocks = {want!r}".replace("'", '"'), file=sys.stderr)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
