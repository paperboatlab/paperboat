#!/usr/bin/env python3
"""usage: scripts/index_from_toolkits.py <toolkits.toml> <index folder> [--name <index name>] : every optional toolkit as a
free Paperboat package in an index (pb#256)

Each pinned release tag of each optional toolkit ([toolkits.commits]) becomes packages/<name>/<version>.toml: one
`toolkit` add-on from its repository at that tag and commit, providing its `blocks`, needing the packages of its
`needs` (any version). `base` is built into Simplicial and is never a package. index.toml names the index. The folder is
written whole: an entry already there is replaced, nothing else in it is touched. Stdlib only.
"""

import json
import sys
from pathlib import Path

if sys.version_info < (3, 11):  # tomllib; macOS's /usr/bin/python3 is 3.9 (#421)
    sys.exit(f"{Path(__file__).name}: needs Python 3.11 or newer, this is {sys.version.split()[0]}")
import tomllib  # noqa: E402


def q(s: str) -> str:
    """A TOML basic string (JSON's escapes are TOML's)."""
    return json.dumps(s, ensure_ascii=False)


def entry(t: dict, tag: str, commit: str) -> str:
    version = tag[1:] if tag.startswith("v") else tag
    lines = [
        "# Made by scripts/index_from_toolkits.py from paperboat's toolkits.toml; the index is the source from here on.",
        "paperboat-package = 1",
        "",
        "[package]",
        f"name        = {q(t['name'])}",
        f"version     = {q(version)}",
        f"description = {q(t.get('description', ''))}",
        'publisher   = "paperboatlab"',
        f"repo        = {q(t['repo'])}",
    ]
    if t.get("needs"):
        lines += ["", "[dependencies]"] + [f"{q(n)} = \"*\"" for n in t["needs"]]
    lines += [
        "",
        "[[addon]]",
        'kind     = "toolkit"',
        f"name     = {q(t['name'])}",
        f"source   = {{ git = {q(t['repo'])}, tag = {q(tag)}, commit = {q(commit)} }}",
        f"provides = [{', '.join(q(b) for b in t.get('blocks', []))}]",
    ]
    return "\n".join(lines) + "\n"


def main(argv: list[str]) -> int:
    args = [a for a in argv if not a.startswith("--")]
    name = argv[argv.index("--name") + 1] if "--name" in argv else "paperboatlab"
    if "--name" in argv:
        args.remove(name)
    if len(args) != 2:
        print(__doc__.split("\n")[0], file=sys.stderr)
        return 2
    registry, out = Path(args[0]), Path(args[1])
    toolkits = tomllib.loads(registry.read_text()).get("toolkits", [])
    (out / "packages").mkdir(parents=True, exist_ok=True)
    if not (out / "index.toml").exists():  # an index's own index.toml (its [signing] key) is kept
        (out / "index.toml").write_text(
            "paperboat-index = 1\n"
            f"name = {q(name)}\n"
            'description = "Paperboat packages: every optional Simplicial toolkit, free"\n')
    n = 0
    for t in toolkits:
        if t.get("kind") == "base":
            continue
        for tag, commit in t.get("commits", {}).items():
            folder = out / "packages" / t["name"]
            folder.mkdir(parents=True, exist_ok=True)
            version = tag[1:] if tag.startswith("v") else tag
            (folder / f"{version}.toml").write_text(entry(t, tag, commit))
            n += 1
    print(f"{n} entries in {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
