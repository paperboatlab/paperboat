#!/usr/bin/env python3
"""usage: scripts/check_version.py : main's version is above the latest release tag, and every file holding it agrees

The version lives in CMakeLists.txt (`project(paperboat VERSION x.y.z)`; main builds it as x.y.z-dev, a tag sets the
rest), apps/cli/package.json, apps/launcher/package.json, apps/share/package.json and their entries in package-lock.json. After a release is
tagged, main moves to the next x.y.z: until it does, main's builds (x.y.z-0.dev) sort below the release, and dnf or apt
take an upgrade to them for a downgrade (QA of 0.5.0, B9). Needs the tags (actions/checkout's fetch-depth: 0).
Exits 1 and says what to change.
"""

import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def parse(v: str) -> tuple[tuple[int, int, int], list[str]] | None:
    """SemVer 2.0 without build metadata: (x, y, z), [pre-release identifiers]; None when it isn't one."""
    m = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?", v)
    if not m:
        return None
    return (int(m[1]), int(m[2]), int(m[3])), (m[4].split(".") if m[4] else [])


def key(v: str):
    """A sort key in SemVer's order: a release above its pre-releases, numeric identifiers below alphanumeric ones."""
    core, pre = parse(v)
    ids = [(0, int(i), "") if i.isdigit() else (1, 0, i) for i in pre]
    return core, not pre, ids


def held() -> dict[str, str]:
    """Each file that holds the version, and what it says."""
    out = {}
    cmake = (ROOT / "CMakeLists.txt").read_text()
    m = re.search(r"^project\(paperboat VERSION ([0-9.]+)", cmake, re.M)
    out["CMakeLists.txt"] = m[1] if m else "(none)"
    for app in ("cli", "launcher", "share"):
        out[f"apps/{app}/package.json"] = json.loads((ROOT / "apps" / app / "package.json").read_text())["version"]
    lock = json.loads((ROOT / "package-lock.json").read_text())["packages"]
    for app in ("cli", "launcher", "share"):
        out[f"package-lock.json apps/{app}"] = lock[f"apps/{app}"]["version"]
    return out


def main() -> int:
    files = held()
    versions = set(files.values())
    if len(versions) != 1:
        print("check_version.py: the files disagree on the version:", file=sys.stderr)
        for f, v in files.items():
            print(f"  {f}: {v}", file=sys.stderr)
        return 1
    version = versions.pop()
    if not parse(version) or parse(version)[1]:
        print(f"check_version.py: {version} isn't x.y.z (a tag sets the pre-release, CMakeLists' PAPERBOAT_PRERELEASE)", file=sys.stderr)
        return 1
    tags = subprocess.run(["git", "tag", "--list", "v*"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split()
    released = [t[1:] for t in tags if parse(t[1:])]
    if not released:
        print("check_version.py: no release tags here: fetch them (actions/checkout's fetch-depth: 0)", file=sys.stderr)
        return 1
    latest = max(released, key=key)
    main_version = f"{version}-dev"  # CMakeLists' PAPERBOAT_PRERELEASE off a tag
    if key(main_version) <= key(latest):
        print(f"check_version.py: main is {main_version}, not above the latest tag v{latest}: its packages would sort below the "
              f"release's. Move main to the next version (CMakeLists.txt, apps/cli, apps/launcher and apps/share package.json, npm install "
              f"--package-lock-only).", file=sys.stderr)
        return 1
    print(f"main is {main_version}, above the latest tag v{latest}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
