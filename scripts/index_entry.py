#!/usr/bin/env python3
"""usage: scripts/index_entry.py <out folder> <platform>=<archive>... --repo <url> --license <id> --requires <range> --paperboat <CLI>

The index entry of an app's release (P9, pb#261), written from the release's own archives (platform: linux-x86_64,
darwin-arm64): <out>/packages-2/<app>/<version>/ with paperboat-package.toml and the app.toml in the archives. The entry
has the app add-on, one source per platform, and an example add-on for each examples/<name>/ they hold; its
paperboat-package number follows --requires (check_index.py's format_of). The app's folder
passes `paperboat app check`, run with --paperboat, or nothing is written. An app's release attaches the folder to
itself; the index's pull request is those two files.
"""

import argparse
import hashlib
import io
import json
import sys
import tarfile
import tomllib
from pathlib import Path

from check_index import app_check, format_of, member, norm, top


def quoted(value: str) -> str:
    return json.dumps(value, ensure_ascii=False)  # a TOML basic string


def stop(why: str):
    sys.exit(f"{Path(__file__).name}: {why}")


def main() -> None:
    p = argparse.ArgumentParser(description="the index entry of an app's release, from its archives")
    p.add_argument("out", type=Path)
    p.add_argument("builds", nargs="+", metavar="platform=archive")
    p.add_argument("--repo", required=True, help="the app's repository: its releases hold the archives")
    p.add_argument("--license", required=True)
    p.add_argument("--requires", required=True, help="the Paperboat versions it installs on, e.g. '>=0.9.0'")
    p.add_argument("--paperboat", required=True, help="the paperboat CLI that runs app check")
    a = p.parse_args()

    builds, first = [], None
    for build in a.builds:
        platform, sep, path = build.partition("=")
        if not sep:
            stop(f"{build}: say which platform it is for (linux-x86_64={build})")
        data = Path(path).read_bytes()
        t = tarfile.open(fileobj=io.BytesIO(data), mode="r:gz")
        folder = top(t)
        toml = member(t, f"{folder}/app.toml") if folder else None
        if toml is None:
            stop(f"{path}: no app.toml in its one folder")
        if first and (folder, toml) != first[1:]:
            stop(f"{path}: its folder or app.toml isn't the first archive's")
        if problems := app_check(a.paperboat, t, folder):
            stop(f"{path}: " + "; ".join(problems))
        first = first or (t, folder, toml)
        builds.append((platform, Path(path).name, hashlib.sha256(data).hexdigest()))

    t, folder, toml = first
    app = tomllib.loads(toml.decode())
    name = app["name"]
    if not folder.startswith(name + "-"):
        stop(f"its archive's folder is {folder}, not {name}-<version>")
    version = folder[len(name) + 1:]
    repo = a.repo.rstrip("/").removesuffix(".git")

    def source(subdir: str = "") -> str:
        sub = f", subdir = {quoted(subdir)}" if subdir else ""
        return "source = [\n" + "".join(
            f"  {{ url = {quoted(f'{repo}/releases/download/v{version}/{file}')}, sha256 = \"{sha}\"{sub}, "
            f"platforms = [{quoted(platform)}] }},\n" for platform, file, sha in builds) + "]\n"

    package = {"name": name, "version": version, "label": app.get("label"), "description": app.get("description"),
               "license": a.license, "publisher": repo.split("/")[-2], "repo": repo, "paperboat": a.requires}
    entry = f"paperboat-package = {format_of(a.requires)}\n\n[package]\n" + "".join(f"{k} = {quoted(v)}\n" for k, v in package.items() if v)
    entry += f'\n[[addon]]\nkind = "app"\nname = {quoted(name)}\n' + source()
    paths = (norm(m.name).split("/") for m in t.getmembers())
    for example in sorted(x[2] for x in paths if len(x) == 4 and x[1] == "examples" and x[3] == "example.toml"):
        meta = tomllib.loads(member(t, f"{folder}/examples/{example}/example.toml").decode())
        if not meta.get("description"):
            stop(f"examples/{example}/example.toml: no description, which the index shows before install")
        entry += (f'\n[[addon]]\nkind = "example"\nname = {quoted(example)}\ndescription = {quoted(meta["description"])}\n'
                  f'app = {quoted(name)}\n' + source(f"examples/{example}"))

    # packages-2/: an app's entry, which a Paperboat before 0.15.0 never reads
    at = a.out / "packages-2" / name / version
    at.mkdir(parents=True, exist_ok=True)
    (at / "paperboat-package.toml").write_text(entry, encoding="utf-8")
    (at / "app.toml").write_bytes(toml)
    print(at)


if __name__ == "__main__":
    main()
