#!/usr/bin/env python3
"""usage: scripts/toolkits_from_index.py <index folder> [toolkits.toml] : toolkits.toml's optional toolkits, from the index
(pb#256)

The index (github.com/paperboatlab/paperboat-index) is the source; toolkits.toml is made from it for one release, for
the Simplicial builds that still read it. Each package with a `toolkit` add-on becomes one [[toolkits]] entry: its
newest version's description, repo, dependencies (as `needs`) and `provides` (as `blocks`), and every version's tag
and commit in [toolkits.commits]. The file's header comment and its base entry are kept; a toolkit already listed
keeps its place, a new one is added after them. Stdlib only.
"""

import json
import sys
from pathlib import Path

if sys.version_info < (3, 11):  # tomllib; macOS's /usr/bin/python3 is 3.9 (#421)
    sys.exit(f"{Path(__file__).name}: needs Python 3.11 or newer, this is {sys.version.split()[0]}")
import tomllib  # noqa: E402


def q(s: str) -> str:
    return json.dumps(s, ensure_ascii=False)


def vkey(v: str) -> tuple:
    return tuple(int(p) if p.isdigit() else -1 for p in v.split("."))


def from_index(root: Path) -> dict[str, dict]:
    out: dict[str, dict] = {}
    for d in sorted((root / "packages").iterdir()):
        versions = sorted((tomllib.loads(f.read_text()) for f in [*d.glob("*.toml"), *d.glob("*/paperboat-package.toml")]), key=lambda e: vkey(e["package"]["version"]))
        kits = [(e, a) for e in versions for a in e.get("addon", []) if a.get("kind") == "toolkit"]
        if not kits:
            continue
        e, a = kits[-1]
        out[d.name] = {"name": d.name, "kind": "optional", "repo": e["package"]["repo"],
                       "description": e["package"].get("description", ""), "needs": list(e.get("dependencies", {})),
                       "blocks": a.get("provides", []), "commits": {k["source"]["tag"]: k["source"]["commit"] for _, k in kits}}
    return out


def render(t: dict) -> str:
    lines = ["[[toolkits]]", f"name = {q(t['name'])}", f"kind = {q(t['kind'])}", f"repo = {q(t['repo'])}",
             f"description = {q(t.get('description', ''))}"]
    if t.get("needs"):
        lines.append(f"needs = [{', '.join(q(n) for n in t['needs'])}]")
    if t.get("blocks"):
        line, rows = "blocks = [", []
        for b in t["blocks"]:
            item = q(b) + ", "
            if len(line) + len(item) > 110:
                rows.append(line.rstrip())
                line = " " * 10
            line += item
        lines += rows + [line.rstrip(", ") + "]"]
    if t.get("commits"):
        lines += ["", "[toolkits.commits]"] + [f"{q(tag)} = {q(c)}" for tag, c in t["commits"].items()]
    return "\n".join(lines) + "\n"


def main(argv: list[str]) -> int:
    if len(argv) not in (1, 2):
        print(__doc__.splitlines()[0], file=sys.stderr)
        return 2
    index = Path(argv[0])
    registry = Path(argv[1]) if len(argv) == 2 else Path(__file__).resolve().parent.parent / "toolkits.toml"
    text = registry.read_text()
    header = text[: text.index("[[toolkits]]")]
    old = tomllib.loads(text).get("toolkits", [])
    new = from_index(index)
    entries = [t for t in old if t.get("kind") == "base"]
    entries += [new.pop(t["name"]) for t in old if t["name"] in new] + [new[n] for n in sorted(new)]
    registry.write_text(header + "\n".join(render(t) for t in entries))
    print(f"{len(entries)} toolkits in {registry}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
