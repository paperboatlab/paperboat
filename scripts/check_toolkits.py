#!/usr/bin/env python3
"""usage: scripts/check_toolkits.py <index folder> : what the package index says each toolkit provides is what its
repository ships, and each of its versions' commit is what its release tag points at

A toolkit's blocks are its folders src/<package>/<block>/<block>.cpp and the types a package's blocks.toml
defines (as `paperboat toolkit info` reads them), less the types Simplicial has built in: a flow missing one
of those never asks for the toolkit. Clones Simplicial ($SIMPLICIAL_REF, default main) and each toolkit's
repository (default branch), so the index's newest version can't drift from them. Exits 1 and prints the right list on a mismatch.
A pinned tag gone or moved fails too (Simplicial would refuse the install); a release tag the index lacks is only noted.
"""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

if sys.version_info < (3, 11):  # tomllib; macOS's /usr/bin/python3 is 3.9 (#421)
    sys.exit(f"{Path(__file__).name}: needs Python 3.11 or newer, this is {sys.version.split()[0]}")
import tomllib  # noqa: E402


def clone(url: str, dest: Path, ref: str | None = None) -> Path:
    subprocess.run(["git", "clone", "-q", "--depth", "1", *(["--branch", ref] if ref else []), url, str(dest)], check=True)
    return dest


def blocks(src: Path) -> set[str]:
    """src/<package>/<block>/<block>.cpp, and src/<package>/blocks.toml's [[blocks]] types."""
    out = {d.name for d in src.glob("*/*") if (d / f"{d.name}.cpp").is_file()}
    for f in src.glob("*/blocks.toml"):
        out |= {b["type"] for b in tomllib.loads(f.read_text()).get("blocks", []) if "type" in b}
    return out


def tag_commits(url: str) -> dict[str, str]:
    """Each tag's commit: an annotated tag's peeled ^{} line wins over its tag object."""
    out: dict[str, str] = {}
    listing = subprocess.run(["git", "ls-remote", "--tags", url], check=True, capture_output=True, text=True).stdout
    for line in listing.splitlines():
        sha, ref = line.split()
        tag = ref.removeprefix("refs/tags/")
        if tag.endswith("^{}"):
            out[tag[:-3]] = sha
        else:
            out.setdefault(tag, sha)
    return out


def pins_differ(pinned: dict[str, str], tags: dict[str, str]) -> list[str]:
    return [f"{t}: pinned {c}, the tag is {tags.get(t, 'gone')}" for t, c in sorted(pinned.items()) if tags.get(t) != c]


assert pins_differ({"v1": "a", "v2": "b", "v3": "c"}, {"v1": "a", "v2": "x"}) == \
    ["v2: pinned b, the tag is x", "v3: pinned c, the tag is gone"]


def version_key(v: str) -> tuple:
    core, _, pre = v.partition("-")
    return tuple(int(p) if p.isdigit() else 0 for p in core.split(".")), pre == "", pre


def toolkits(index: Path) -> list[dict]:
    """Each toolkit package of the index as `paperboat toolkit list` shows it: the newest version's repository and
    blocks, every version's tag and commit."""
    entries = [tomllib.loads(f.read_text()) for tree in ("packages", "packages-2")  # check_index.py's TREES
               for f in [*index.glob(f"{tree}/*/*.toml"), *index.glob(f"{tree}/*/*/paperboat-package.toml")]]
    out: dict[str, dict] = {}
    for e in sorted(entries, key=lambda e: version_key(e["package"]["version"])):
        for a in e.get("addon", []):
            if a.get("kind") != "toolkit":
                continue
            name, source = e["package"]["name"], a["source"]
            t = out.setdefault(name, {"name": name, "commits": {}})
            t.update(repo=e["package"].get("repo") or source["git"], blocks=a.get("provides", []))
            if "tag" in source:
                t["commits"][source["tag"]] = source["commit"]
    return [out[n] for n in sorted(out)]


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__.splitlines()[0], file=sys.stderr)
        return 2
    entries = toolkits(Path(sys.argv[1]))
    if not entries:
        print(f"{sys.argv[1]}: no toolkit package: not a package index?", file=sys.stderr)
        return 1
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        simplicial = clone("https://github.com/paperboatlab/simplicial.git", Path(tmp) / "simplicial", os.environ.get("SIMPLICIAL_REF", "main"))
        builtin = blocks(simplicial / "engine/toolkit/src")
        for e in entries:
            repo = clone(e["repo"], Path(tmp) / e["name"])
            want = sorted(blocks(repo / "engine/toolkit" / e["name"] / "src") - builtin)
            tags = tag_commits(e["repo"])
            if bad := pins_differ(e["commits"], tags):
                failed += 1
                print(f"{e['name']}: the index's commits aren't what the tags point at:", *bad, sep="\n  ", file=sys.stderr)
            if loose := sorted(t for t in tags if t.startswith("v") and t not in e["commits"]):
                print(f"{e['name']}: not in the index, so Simplicial won't install it: {', '.join(loose)}")
            have = e["blocks"]
            if sorted(have) == want:
                print(f"{e['name']}: {len(want)} blocks, as it ships")
                continue
            failed += 1
            print(f"{e['name']}: blocks differ from what it ships (less Simplicial's built-ins)", file=sys.stderr)
            if extra := sorted(set(have) - set(want)):
                print(f"  listed, but built in or not shipped: {', '.join(extra)}", file=sys.stderr)
            if missing := sorted(set(want) - set(have)):
                print(f"  shipped, not listed: {', '.join(missing)}", file=sys.stderr)
            print(f"  provides = {want!r}".replace("'", '"'), file=sys.stderr)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
