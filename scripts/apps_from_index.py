#!/usr/bin/env python3
"""usage: scripts/apps_from_index.py <index folder> [apps.toml] : apps.toml's entries for the index's apps (P9, pb#261)

The index (github.com/paperboatlab/paperboat-index) is the source of each app it has: its package's newest version (not a
pre-release) with an `app` add-on, and the app.toml beside that entry (packages/<app>/<version>/app.toml, or the same
under packages-2/). apps.toml is
made from it, for older clients and as the fallback when no index is cached; it goes when the index lists the apps.
Each such app's [[apps]] entry is written from its app.toml (the keys apps.toml knows, `icon` left out) and its package's
`repo`; it keeps its place, and a new one goes after the others. An app the index hasn't (yet) stays as it is written,
comments and all, and so does the file's header. Stdlib only.
"""

import json
import sys
from pathlib import Path

if sys.version_info < (3, 11):  # tomllib; macOS's /usr/bin/python3 is 3.9 (#421)
    sys.exit(f"{Path(__file__).name}: needs Python 3.11 or newer, this is {sys.version.split()[0]}")
import tomllib  # noqa: E402

KEYS = ["name", "label", "repo", "description", "runtimes", "launch", "needs", "port", "commands", "hosts", "opens", "views", "uses", "packages"]


def vkey(v: str) -> tuple:
    core, _, pre = v.partition("-")
    return tuple(int(p) if p.isdigit() else 0 for p in core.split(".")), pre == "", pre


def from_index(root: Path) -> dict[str, dict]:
    out: dict[str, tuple[str, dict]] = {}
    # an entry is <version>.toml or <version>/paperboat-package.toml (QA of 0.6.0, NB3)
    for f in sorted(f for tree in ("packages", "packages-2")  # check_index.py's TREES
                    for f in [*root.glob(f"{tree}/*/*.toml"), *root.glob(f"{tree}/*/*/paperboat-package.toml")]):
        e = tomllib.loads(f.read_text())
        version = e["package"]["version"]
        beside = root / f.relative_to(root).parts[0] / e["package"]["name"] / version / "app.toml"
        if "-" in version or not beside.is_file() or not any(a.get("kind") == "app" for a in e.get("addon", [])):
            continue
        app = tomllib.loads(beside.read_text())
        if e["package"].get("repo"):
            app["repo"] = e["package"]["repo"]
        name = app["name"]
        if name not in out or vkey(version) > vkey(out[name][0]):
            out[name] = version, app
    return {name: app for name, (_, app) in out.items()}


def value(v) -> str:
    if isinstance(v, dict):
        return "{ " + ", ".join(f"{k} = {value(x)}" for k, x in v.items()) + " }" if v else "{}"
    if isinstance(v, list):
        return "[" + ", ".join(value(x) for x in v) + "]"
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return str(v)
    return json.dumps(v, ensure_ascii=False)


def render(app: dict) -> str:
    return "[[apps]]\n" + "".join(f"{k.ljust(12)}= {value(app[k])}\n" for k in KEYS if k in app)


def blocks(text: str) -> tuple[str, list[tuple[str, str]]]:
    """The header, then each [[apps]] block as (its name, its text as written)."""
    parts = ("\n" + text if text.startswith("[[apps]]\n") else text).split("\n[[apps]]\n")
    out = []
    for p in parts[1:]:
        body = "[[apps]]\n" + p
        out.append((tomllib.loads(body)["apps"][0]["name"], body))
    return parts[0], out


def main(argv: list[str]) -> int:
    if len(argv) not in (1, 2):
        print(__doc__.splitlines()[0], file=sys.stderr)
        return 2
    index = Path(argv[0])
    registry = Path(argv[1]) if len(argv) == 2 else Path(__file__).resolve().parent.parent / "apps.toml"
    header, old = blocks(registry.read_text())
    new = from_index(index)
    made = [render(new.pop(name)) if name in new else body for name, body in old] + [render(new[n]) for n in sorted(new)]
    text = header + "".join("\n" + b for b in made)  # as it was split: each block after the newline before it
    registry.write_text(text[1:] if not header and text.startswith("\n") else text)
    print(f"{len(made)} apps in {registry}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
