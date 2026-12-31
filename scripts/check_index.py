#!/usr/bin/env python3
"""usage: scripts/check_index.py <index folder> [--base <git rev>] [--platform <indexes.toml>] [--paperboat <CLI>] : the
checks a Paperboat index's CI runs (pb#256)

Each add-on's pinned git source must still be what its tag points at (a tag gone or moved fails: the install
would be refused). With --base (the index is a git repository, e.g. a PR's base), a packages/<name>/<version>.toml
that already existed at that revision must be unchanged: a published version is never rewritten, add a new one; one
version has one entry. A package may only leave as a whole, and only when left.toml says so on a line of its own:
`<name> = { date = 2026-12-31, instead = "<package of this index>" }`. A name there stays taken: it has no entry, and
(with --base) its line is never taken out. packages-2/ is read as packages/ is, and every check here holds for both, taken as one list: a
name and version in both is refused. So is an entry whose paperboat-package number is not the one its `paperboat`
requirement asks for: 2 when that is 0.20.0 or later, else 1.
An entry added since --base says enough of what it needs: each of its toolkits the Simplicial it works with
(`host`), each of its [dependencies] the versions it takes. A published entry stays as it is.
With --platform (a paperboat release's indexes.toml), an index.toml that declares a [signing] key must find that same
key recorded for it there: a Paperboat without it refuses the index, so the key ships in a release first.
Each example add-on (a kind paperboat's kinds.toml installs `via = "example"`, pb#296) must say its `description` and
`app`, which are shown before install, and its pinned git commit (or archive, P9) must have an example.toml (in its
`subdir`, else at the top) whose `app` is that app.
An app's package (an `app` add-on, P9, pb#261) is named after its app, its app add-on is its release's archive (a url
source with its sha256), which downloads and matches, holds one folder <app>-<version> (the package's version), and
its app.toml is byte for byte packages/<name>/<version>/app.toml, which must be there: what paperboat reads before
install. Of each app's newest version, the home port is in 30471-30499 and one app's only, and a file type it opens,
a command word it adds and an add-on kind it hosts are each one app's only: the index is the referee for its apps (the
owner, 2026-12-08). The app's folder in its archive passes `paperboat app check`, run with --paperboat (the CLI the
index's CI builds): the same rules, not a copy, so what paperboat refuses the index refuses (QA of 0.6.0, NB2). Each
entry, and each runtime add-on's runtime.toml, passes its `paperboat package check` as well: an install passes over a key
it doesn't know, so a typo has to be found here.
A runtime add-on (a kind installed `via = "runtime"`) has its runtime.toml's image pinned by digest, with a signer,
and that digest signed by it: scripts/check_runtime_signers.py (cosign) checks it.
PAPERBOAT_TEST_HTTPS=<file:// folder> stands in for the web in the tests (https://host/path is <folder>/host/path).
Each add-on's prebuilt plugin (`plugin = { url, sha256 }`, simplicial#412) must still be those bytes at that URL: one
gone or changed fails, as the install would refuse it.
That `paperboat index add` reads the index cleanly is checked by the CI itself. Exits 1 on any failure.
"""

import datetime
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

if sys.version_info < (3, 11):  # tomllib; macOS's /usr/bin/python3 is 3.9 (#421)
    sys.exit(f"{Path(__file__).name}: needs Python 3.11 or newer, this is {sys.version.split()[0]}")
import tomllib  # noqa: E402

from check_toolkits import tag_commits


TREES = ("packages", "packages-2")  # paperboat's kIndexTrees: a Paperboat before 0.15.0 reads only packages/
LEFT = "left.toml"  # the packages that have left the index; paperboat reads it where it is signed
FORMAT = 2  # the latest paperboat-package number of an entry
FITS_SINCE = (0, 20, 0)  # the first Paperboat that takes the newest version that fits it: an entry that asks for it is 2
EXAMPLE_HOST_SINCE = (0, 21, 0)  # the first that reads an example's `host` as its app's versions (paperboat#1254)


def floor_of(requires: str) -> tuple[int, ...]:
    """The oldest Paperboat the range `requires` takes: its highest lower bound, (0, 0, 0) for one with none."""
    return max((tuple(int(x) for x in m.groups()[1:])
                for m in re.finditer(r"(>=|<=|<|\^|=)?[ \t]*v?(\d+)\.(\d+)\.(\d+)(?:[-+][0-9A-Za-z.-]+)?", requires)
                if m[1] not in ("<", "<=")), default=(0, 0, 0))


def floor_of(requires: str) -> tuple[int, ...]:
    """The oldest Paperboat the range `requires` takes: its highest lower bound, (0, 0, 0) for one with none."""
    return max((tuple(int(x) for x in m.groups()[1:])
                for m in re.finditer(r"(>=|<=|<|\^|=)?[ \t]*v?(\d+)\.(\d+)\.(\d+)(?:[-+][0-9A-Za-z.-]+)?", requires)
                if m[1] not in ("<", "<=")), default=(0, 0, 0))


def format_of(requires: str) -> int:
    """The paperboat-package number of an entry whose `paperboat` range is `requires`: 2 when no Paperboat before
    FITS_SINCE is in the range. Such a one passes over 2 and takes the newest version of 1, so it is never offered a
    version it can't install. Else 1, which every Paperboat reads."""
    return 2 if floor_of(requires) >= FITS_SINCE else 1


def entries(root: Path) -> list[Path]:
    """Every <name>/<version>.toml and <name>/<version>/paperboat-package.toml of packages/ and packages-2/ (an app's
    app.toml is in the folder <version>/ beside it)."""
    return sorted(f for tree in TREES for f in
                  [f for f in root.glob(f"{tree}/*/*.toml") if not f.name.endswith(".app.toml")] +
                  list(root.glob(f"{tree}/*/*/paperboat-package.toml")))


def version_dir(f: Path) -> Path:
    """<tree>/<name>/<version>/ of an entry, wherever the entry sits: its app.toml's folder."""
    return f.parent if f.name == "paperboat-package.toml" else f.parent / f.stem


def layout(root: Path) -> list[str]:
    """One entry per version: <version>.toml, or <version>/paperboat-package.toml, which a Paperboat before 0.6.0 never
    reads (QA of 0.6.0, NB3): an entry it can't read goes there, and paperboat skips the folder's when both are. Nor is
    a version in both packages/ and packages-2/, and every entry has the format its requirement asks for."""
    bad = [f"{f.relative_to(root)} and {f.parent.name}.toml beside its folder are both version {f.parent.name}: keep one"
           for tree in TREES for f in sorted(root.glob(f"{tree}/*/*/paperboat-package.toml"))
           if (f.parent.parent / f"{f.parent.name}.toml").exists()]
    at: dict[tuple[str, str], dict[str, Path]] = {}  # (name, version) -> tree -> its entry
    for f in entries(root):
        tree, name, version = version_dir(f).relative_to(root).parts
        at.setdefault((name, version), {})[tree] = f.relative_to(root)
        m = tomllib.loads(f.read_text())
        n, requires = m.get("paperboat-package"), str(m.get("package", {}).get("paperboat", ""))
        want = format_of(requires)
        said = f"{f.relative_to(root)}: paperboat-package = {n}"
        if isinstance(n, int) and n > FORMAT:
            bad.append(f"{said}, later than {FORMAT}: Paperboat would pass over it without a word")
        elif n == 1 and want == 2:
            bad.append(f'{said}, but it asks for paperboat "{requires}": that is paperboat-package = 2, or an older Paperboat offers it and can\'t install it')
        elif n == 2 and want == 1:
            bad.append(f'{said}, but a Paperboat before 0.20.0 fits "{requires}": that is paperboat-package = 1, or that one never gets it')
    return bad + [f"{' and '.join(str(f) for f in both.values())} are both {name} {version}: keep one"
                  for (name, version), both in sorted(at.items()) if len(both) > 1]


def pins(root: Path) -> list[str]:
    bad, tags = [], {}
    for f in entries(root):
        for a in tomllib.loads(f.read_text()).get("addon", []):
            s = a.get("source", {})
            if not isinstance(s, dict) or not {"git", "tag", "commit"} <= s.keys():
                continue
            if s["git"] not in tags:
                tags[s["git"]] = tag_commits(s["git"])
            have = tags[s["git"]].get(s["tag"])
            if have != s["commit"]:
                now = have[:12] if have else "gone"
                bad.append(f"{f.relative_to(root)}: {a.get('name')} {s['tag']} is {now}, pinned {s['commit'][:12]}")
    return bad


# The kinds the platform installs as examples, apps and runtimes: paperboat's own kinds.toml, beside this script's folder.
HANDLES = tomllib.loads((Path(__file__).resolve().parent.parent / "kinds.toml").read_text()).get("handles", [])
EXAMPLE_KINDS = {h["kind"] for h in HANDLES if h.get("via") == "example"}
APP_KINDS = {h["kind"] for h in HANDLES if h.get("via") == "app"}
RUNTIME_KINDS = {h["kind"] for h in HANDLES if h.get("via") == "runtime"}


def example_toml(git: str, commit: str, subdir: str = "") -> tuple[dict | None, str]:
    """The example.toml in `subdir` (else the top) of `git` at `commit`, read; else None and why: the commit can't be
    fetched (git's words), or it has none."""
    with tempfile.TemporaryDirectory() as d:
        run = lambda *a: subprocess.run(["git", "-C", d, *a], capture_output=True, text=True)
        if run("init", "-q").returncode:
            return None, "git init failed"
        if (got := run("fetch", "-q", "--depth", "1", git, commit)).returncode:
            why = (got.stderr.strip().splitlines() or ["git fetch failed"])[-1]
            return None, f"{git} at {commit[:12]} can't be fetched ({why})"
        shown = run("show", f"FETCH_HEAD:{subdir.strip('/') + '/' if subdir else ''}example.toml")
        return (tomllib.loads(shown.stdout), "") if shown.returncode == 0 else (None, "")


def archived_example(s: dict) -> tuple[dict | None, str]:
    """The example.toml in an archive source's `subdir` (in its one folder), read; else None and why: the archive's
    own failure (it can't be downloaded, or doesn't match its sha256), or "" when it simply has none."""
    t, why = archive(s["url"], s["sha256"])
    if t is None:
        return None, why
    folder = top(t)
    sub = s.get("subdir", "").strip("/")
    got = member(t, f"{folder}/{sub}/example.toml" if sub else f"{folder}/example.toml") if folder else None
    return (tomllib.loads(got.decode()), "") if got is not None else (None, "")


def examples(root: Path) -> list[str]:
    bad = []
    for f in entries(root):
        m = tomllib.loads(f.read_text())
        requires = str(m.get("package", {}).get("paperboat", ""))
        for a in m.get("addon", []):
            if a.get("kind") not in EXAMPLE_KINDS:
                continue
            at = f"{f.relative_to(root)}: example {a.get('name')}"
            missing = [k for k in ("description", "app") if not a.get(k)]
            if missing:
                bad.append(f"{at}: say its {' and '.join(missing)} (shown before the package is installed)")
            if a.get("host") and floor_of(requires) < EXAMPLE_HOST_SINCE:
                since = ".".join(map(str, EXAMPLE_HOST_SINCE))
                bad.append(f'{at}: a Paperboat before {since} reads its host as that Paperboat\'s version: paperboat = ">={since}" and paperboat-package = 2')
            for s in a.get("source", {}) if isinstance(a.get("source"), list) else [a.get("source", {})]:  # each build (pb#415)
                if isinstance(s, dict) and ({"git", "commit"} <= s.keys() or {"url", "sha256"} <= s.keys()):
                    t, why = example_toml(s["git"], s["commit"], s.get("subdir", "")) if "git" in s else archived_example(s)
                    if why:  # the download failed: said as it is, not as a missing example.toml (QA N10)
                        bad.append(f"{at}: {why}")
                    elif t is None:
                        where = f"in {s['subdir']}" if s.get("subdir") else "at its top"
                        pinned = f"{s['git']} at {s['commit'][:12]}" if "git" in s else s["url"]
                        bad.append(f"{at}: {pinned} has no example.toml {where}")
                    elif a.get("app") and t.get("app") != a["app"] and not (t.get("kind") == "hub" and a["app"] == "malachite"):
                        bad.append(f"{at}: its app is {a['app']}, but its example.toml says {t.get('app') or 'none'}")
    return bad


def fetch(url: str) -> bytes:
    test = os.environ.get("PAPERBOAT_TEST_HTTPS")
    if test and url.startswith("https://"):
        url = test.rstrip("/") + "/" + url[len("https://"):]
    with urllib.request.urlopen(url, timeout=300) as r:
        return r.read()


_archives: dict[tuple[str, str], tuple[tarfile.TarFile | None, str]] = {}


def archive(url: str, sha256: str) -> tuple[tarfile.TarFile | None, str]:
    """The archive at `url`, opened, once it matches `sha256`; else None and why. Each downloaded once."""
    if (url, sha256) not in _archives:
        try:
            data = fetch(url)
        except Exception as e:  # noqa: BLE001: any failure to download is said
            _archives[url, sha256] = None, f"{url} can't be downloaded ({e})"
        else:
            got = hashlib.sha256(data).hexdigest()
            _archives[url, sha256] = ((tarfile.open(fileobj=io.BytesIO(data), mode="r:gz"), "") if got == sha256 else
                                      (None, f"{url} doesn't match its sha256 (it is {got[:12]}…, pinned {sha256[:12]}…)"))
    return _archives[url, sha256]


def norm(name: str) -> str:
    while name.startswith("./"):
        name = name[2:]
    return name.strip("/")


def top(t: tarfile.TarFile) -> str | None:
    tops = {norm(m.name).split("/")[0] for m in t.getmembers() if norm(m.name) not in ("", ".")}
    return tops.pop() if len(tops) == 1 else None


def member(t: tarfile.TarFile, path: str) -> bytes | None:
    for m in t.getmembers():
        if norm(m.name) == path and m.isfile():
            return t.extractfile(m).read()
    return None


def vkey(v: str) -> tuple:
    core, _, pre = v.partition("-")
    return tuple(int(p) if p.isdigit() else 0 for p in core.split(".")), pre == "", pre


def plugins(root: Path) -> list[str]:
    """Each add-on's prebuilt plugin (plugin = { url, sha256 }, simplicial#412): still those bytes at that URL."""
    bad, seen = [], {}
    for f in entries(root):
        for a in tomllib.loads(f.read_text()).get("addon", []):
            p = a.get("plugin")
            if not isinstance(p, dict) or not {"url", "sha256"} <= p.keys():
                continue
            if p["url"] not in seen:
                try:
                    seen[p["url"]] = hashlib.sha256(fetch(p["url"])).hexdigest() if p["url"].startswith("https://") else None
                except OSError:
                    seen[p["url"]] = None
            have = seen[p["url"]]
            if have != p["sha256"]:
                bad.append(f"{f.relative_to(root)}: {a.get('name')}'s plugin {p['url']} "
                           f"{'can not be fetched' if have is None else 'is ' + have[:12]}, pinned {p['sha256'][:12]}")
    return bad


def app_check(paperboat: str | None, t: tarfile.TarFile, folder: str) -> list[str]:
    """What `paperboat app check` says about the app's folder `folder` in its archive `t`: the same rules, run by the
    paperboat the index's CI builds, not a copy of them (QA of 0.6.0, NB2). An app.toml it refuses would hide the app
    from every Paperboat that reads the index, with a warning on each command."""
    if not paperboat:
        return [f"{folder}/app.toml can't be checked as paperboat checks it: give --paperboat <the paperboat CLI>"]
    with tempfile.TemporaryDirectory() as d:
        try:
            t.extractall(d, members=[m for m in t.getmembers() if norm(m.name) == folder or norm(m.name).startswith(folder + "/")],
                         filter="data")
        except (tarfile.TarError, OSError) as e:  # a link out, a path out: paperboat refuses such an archive too
            return [f"{folder} can't be unpacked: {e}"]
        env = {**os.environ, "HOME": d, "PAPERBOAT_HOME": f"{d}/home", "PAPERBOAT_RUNTIME_DIR": f"{d}/run"}
        r = subprocess.run([paperboat, "app", "check", "--json", f"{d}/{folder}"], capture_output=True, text=True, env=env)
        try:
            problems = json.loads(r.stdout).get("problems") if r.returncode in (0, 1) else None
        except json.JSONDecodeError:
            problems = None
        if problems is None:
            return [f"{folder}: paperboat app check failed (exit {r.returncode}): {(r.stderr or r.stdout).strip()}"]
        return [p.replace(f"{d}/", "") for p in problems]


def package_check(paperboat: str, f: Path) -> list[str]:
    """What `paperboat package check` says about an entry or a runtime.toml, without its file's name."""
    with tempfile.TemporaryDirectory() as d:
        env = {**os.environ, "HOME": d, "PAPERBOAT_HOME": f"{d}/home", "PAPERBOAT_RUNTIME_DIR": f"{d}/run"}
        r = subprocess.run([paperboat, "package", "check", "--json", str(f.resolve())], capture_output=True, text=True, env=env)
        try:
            return [p.removeprefix(f"{f.resolve()}: ") for p in json.loads(r.stdout)["problems"]]
        except (json.JSONDecodeError, KeyError, TypeError):
            return [f"paperboat package check failed (exit {r.returncode}): {(r.stderr or r.stdout).strip()}"]


def manifests(root: Path, paperboat: str | None) -> list[str]:
    return [f"{f.relative_to(root)}: {p}" for f in entries(root) for p in package_check(paperboat, f)] if paperboat else []


def platform_kinds(paperboat: str) -> set[str] | None:
    """The add-on kinds the paperboat the index's CI builds declares: the platform's own and the runtimes' (`addon kinds`),
    in a home of its own where no app is installed; None when it can't say."""
    with tempfile.TemporaryDirectory() as d:
        env = {**os.environ, "HOME": d, "PAPERBOAT_HOME": f"{d}/home", "PAPERBOAT_RUNTIME_DIR": f"{d}/run"}
        r = subprocess.run([paperboat, "addon", "kinds", "--json"], capture_output=True, text=True, env=env)
        try:
            return {k["kind"] for k in json.loads(r.stdout)} if r.returncode == 0 else None
        except (json.JSONDecodeError, KeyError, TypeError):
            return None


def apps(root: Path, paperboat: str | None = None) -> list[str]:
    bad, newest = [], {}  # package -> (version, its app.toml, where that is) of its newest version
    # 0.5.0 reads every packages/<name>/*.toml as an entry and warns about one that isn't, on every command (QA N11)
    for f in sorted(f for tree in TREES for f in root.glob(f"{tree}/*/*.app.toml")):
        bad.append(f"{f.relative_to(root)}: an app's app.toml is {f.relative_to(root).parts[0]}/<name>/<version>/app.toml; "
                   "here Paperboat reads it as an entry and warns on every command")
    for f in entries(root):
        e = tomllib.loads(f.read_text())
        pkg, ver = e.get("package", {}).get("name", ""), e.get("package", {}).get("version", "")
        at = str(f.relative_to(root))
        for a in e.get("addon", []):
            if a.get("kind") not in APP_KINDS:
                continue
            name, s = a.get("name", ""), a.get("source", {})
            if name != pkg:
                bad.append(f"{at}: an app's package is named after it: app {name} in package {pkg}")
            beside = version_dir(f).parent / ver / "app.toml"
            shown = str(beside.relative_to(root))
            if not beside.is_file() or beside.is_symlink():
                bad.append(f"{shown} is missing: an app's package has its app.toml beside it, read before install")
            # one archive, or one per machine it is built for (pb#415): each is checked
            builds = s if isinstance(s, list) else [s]
            if not builds or not all(isinstance(b, dict) and {"url", "sha256"} <= b.keys() for b in builds):
                bad.append(f"{at}: app {name}: an app add-on is its release's archive (a url source with its sha256, or one per platform)")
                continue
            for b in builds:
                on = f" ({', '.join(b['platforms'])})" if len(builds) > 1 and b.get("platforms") else ""
                t, why = archive(b["url"], b["sha256"])
                if t is None:
                    bad.append(f"{at}: app {name}{on}: {why}")
                    continue
                folder = top(t)
                if folder != f"{name}-{ver}":
                    bad.append(f"{at}: app {name}{on}: its archive's folder is {folder or 'not one folder'}, not {name}-{ver}")
                own = member(t, f"{folder}/app.toml") if folder else None
                if own is None:
                    bad.append(f"{at}: app {name}{on}: its archive has no app.toml at its top")
                elif beside.is_file() and beside.read_bytes() != own:
                    bad.append(f"{shown} isn't the app.toml in its archive: copy it from the release")
                if own is not None:
                    bad += [f"{at}: app {name}{on}: {p}" for p in app_check(paperboat, t, folder)]
            if beside.is_file() and (pkg not in newest or vkey(ver) > vkey(newest[pkg][0])):
                try:
                    newest[pkg] = ver, tomllib.loads(beside.read_text()), shown
                except tomllib.TOMLDecodeError as err:
                    bad.append(f"{shown} doesn't read: {err}")
    ports, opens, words, hosts, primary = {}, {}, {}, {}, {}
    for pkg in sorted(newest):
        ver, t, at = newest[pkg]
        app = t.get("name", pkg)
        port = t.get("port")
        if not isinstance(port, int) or not 30471 <= port <= 30499:
            bad.append(f"{at}: port {port} isn't a home port (30471-30499)")
        elif port in ports:
            bad.append(f"{at}: port {port} is both {ports[port]}'s and {app}'s")
        else:
            ports[port] = app
        for ext in t.get("opens", []):
            if ext in opens:
                bad.append(f"{at}: .{ext} is opened by both {opens[ext]} and {app}: one app opens a type")
            opens.setdefault(ext, app)
        for w in t.get("commands", []):  # one app's own rules (a word of paperboat's, a kind it installs) are app check's
            if w in words:
                bad.append(f"{at}: the command word {w} is both {words[w]}'s and {app}'s: one app adds a word")
            words.setdefault(w, app)
        for k in t.get("hosts", []):
            if k in hosts:
                bad.append(f"{at}: the add-on kind {k} is hosted by both {hosts[k]} and {app}: one app hosts a kind")
            hosts.setdefault(k, app)
        # Actions may name another app's file types, and may combine file types and places such as @hub or @station.
        # Primary handlers apply to file types only; the places don't own a file's default action.
        for action in t.get("actions", []):
            if not isinstance(action, dict) or action.get("primary") is not True:
                continue
            types = action.get("types", [])
            if not isinstance(types, list):
                continue  # paperboat app check reports the malformed declaration
            for ext in types:
                if not isinstance(ext, str) or ext.startswith("@"):
                    continue
                if ext in primary and primary[ext] != app:
                    bad.append(f"{at}: .{ext} has primary actions in both {primary[ext]} and {app}")
                else:
                    primary[ext] = app
    # a kind an app uses that nobody declares hears no packages.changed, ever: a typo (QA of 0.6.0, N12). Known: the
    # platform's and the runtimes' (paperboat's own), and what the index's apps host
    if paperboat and any(newest[pkg][1].get("uses") for pkg in newest):
        own = platform_kinds(paperboat)
        if own is None:
            bad.append("the kinds an app uses can't be checked: `paperboat addon kinds` failed")
        else:
            for pkg in sorted(newest):
                _, t, at = newest[pkg]
                for k in t.get("uses", []):
                    if k not in own and k not in hosts:
                        bad.append(f"{at}: uses has '{k}', a kind no runtime, app or index declares")
    return bad


def runtime_toml(s: dict) -> tuple[bytes | None, str]:
    """A runtime add-on's runtime.toml from its archive or repository (in its subdir), else None and why."""
    sub = s.get("subdir", "").strip("/")
    path = f"{sub}/runtime.toml" if sub else "runtime.toml"
    if {"url", "sha256"} <= s.keys():
        t, why = archive(s["url"], s["sha256"])
        if t is None:
            return None, why
        folder = top(t)
        got = member(t, f"{folder}/{path}") if folder else None
        return (got, "") if got is not None else (None, f"its archive has no {path} in its one folder")
    if {"git", "commit"} <= s.keys():
        with tempfile.TemporaryDirectory() as d:
            run = lambda *a: subprocess.run(["git", "-C", d, *a], capture_output=True)
            if run("init", "-q").returncode or run("fetch", "-q", "--depth", "1", s["git"], s["commit"]).returncode:
                return None, f"{s['git']} at {s['commit'][:12]} can't be fetched"
            shown = run("show", f"FETCH_HEAD:{path}")
            return (shown.stdout, "") if shown.returncode == 0 else (None, f"{s['git']} at {s['commit'][:12]} has no {path}")
    return None, "a runtime add-on in an index is an archive or a repository at a commit"


def runtimes(root: Path, paperboat: str | None = None) -> list[str]:
    bad = []
    signers = Path(__file__).resolve().parent / "check_runtime_signers.py"
    for f in entries(root):
        for a in tomllib.loads(f.read_text()).get("addon", []):
            if a.get("kind") not in RUNTIME_KINDS or not isinstance(a.get("source"), dict):
                continue
            at = f"{f.relative_to(root)}: runtime {a.get('name')}"
            text, why = runtime_toml(a["source"])
            if text is None:
                bad.append(f"{at}: {why}")
                continue
            if paperboat:
                with tempfile.TemporaryDirectory() as d:
                    (Path(d) / "runtime.toml").write_bytes(text)
                    bad += [f"{at}: {p}" for p in package_check(paperboat, Path(d) / "runtime.toml")]
            image = tomllib.loads(text.decode()).get("image", {})
            if not image.get("digest"):
                bad.append(f"{at}: its image isn't pinned by digest (image.digest): an index's runtime is the image it was checked as")
            elif not image.get("signer"):
                bad.append(f"{at}: its image names no signer (image.signer), so its digest can't be checked")
            else:
                with tempfile.TemporaryDirectory() as d:
                    (Path(d) / "runtime.toml").write_bytes(text)
                    r = subprocess.run([sys.executable, str(signers), str(Path(d) / "runtime.toml")], capture_output=True, text=True)
                if r.returncode:
                    errors = [line.split("::", 2)[-1] for line in r.stdout.splitlines() if line.startswith("::error")]
                    bad.append(f"{at}: {errors[0] if errors else (r.stderr or r.stdout).strip()}")
    return bad


def left(text: str) -> dict:
    """left.toml: each package that has left, by name."""
    return tomllib.loads(text)


def departures(root: Path, base: str | None = None) -> list[str]:
    """left.toml says which packages have left, when, and what to install instead. Their names stay taken: none has an
    entry, and no line that `base` has is gone."""
    gone = left((root / LEFT).read_text()) if (root / LEFT).is_file() else {}
    have = {version_dir(f).parent.name for f in entries(root)}
    bad = []
    for name, line in gone.items():
        if not (isinstance(line, dict) and line.keys() == {"date", "instead"} and type(line["date"]) is datetime.date
                and isinstance(line["instead"], str)):
            bad.append(f'{LEFT}: {name}: say when it left and what to install instead: '
                       f'{name} = {{ date = 2026-12-31, instead = "<package>" }}')
        elif line["instead"] not in have:
            bad.append(f"{LEFT}: {name}: instead = \"{line['instead']}\", but the index has no such package")
        if name in have:
            bad.append(f"{name} has left the index ({LEFT}), so it has no entry: the name stays taken")
    if base:
        before = subprocess.run(["git", "-C", str(root), "show", f"{base}:./{LEFT}"], capture_output=True, text=True)
        if before.returncode == 0:
            bad += [f"{LEFT}: the line of {name} is gone: it stays, so that the name stays taken"
                    for name in left(before.stdout) if name not in gone]
    return bad


def says_too_little(root: Path, base: str) -> list[str]:
    """A toolkit of an entry added since `base` names the Simplicial it works with, and each of its dependencies the
    versions it takes (paperboat#1254)."""
    out = subprocess.run(["git", "-C", str(root), "diff", "--name-only", "--diff-filter=A", "--no-renames", "--relative",
                          base, "HEAD", "--", *TREES], check=True, capture_output=True, text=True).stdout
    added = set(out.splitlines())
    bad = []
    for f in entries(root):
        at = f.relative_to(root).as_posix()
        if at not in added:
            continue
        m = tomllib.loads(f.read_text())
        for a in m.get("addon", []):
            if a.get("kind") == "toolkit" and floor_of(str(a.get("host", ""))) == (0, 0, 0):
                bad.append(f'{at}: toolkit {a.get("name")}: say the Simplicial it works with, host = ">=x.y.z"')
        for name, requires in m.get("dependencies", {}).items():
            if floor_of(str(requires)) == (0, 0, 0):
                bad.append(f'{at}: dependency {name} = "{requires}" takes any version: say the ones it works with, "^x.y.z"')
    return bad


def rewritten(root: Path, base: str) -> list[str]:
    out = subprocess.run(["git", "-C", str(root), "diff", "--name-status", "--no-renames", "--relative", base, "HEAD",
                          "--", *TREES], check=True, capture_output=True, text=True).stdout
    changes = [line.split("\t", 1) for line in out.splitlines()]
    gone = left((root / LEFT).read_text()) if (root / LEFT).is_file() else {}
    # a published entry goes only with its whole package, which left.toml then names (departures() refuses a name there
    # that still has an entry)
    return [f"{path} is published: add a new version instead of changing it" for status, path in changes
            if status != "A" and not (status == "D" and path.split("/")[1] in gone)]


# One Ed25519 key, its .pub comment allowed (printable, one line) and dropped: as paperboat reads it (kSshEd25519).
KEY = re.compile(r"(ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI[A-Za-z0-9+/]{43})( [ -~]*)?")


def bare(key: str) -> str | None:
    m = KEY.fullmatch(key)
    return m.group(1) if m else None


assert bare("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI" + "A" * 43 + " a comment") == "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI" + "A" * 43
assert bare("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI" + "A" * 43 + "\nssh-ed25519 x") is None


def unreleased_key(root: Path, platform: Path) -> list[str]:
    index = tomllib.loads((root / "index.toml").read_text())
    declared = index.get("signing", {}).get("key", "")
    if not declared:
        return []
    shipped = [i["key"] for i in tomllib.loads(platform.read_text()).get("index", []) if i.get("name") == index.get("name") and i.get("key")]
    for what, key in [("index.toml's [signing] key", declared)] + [(f"{platform}'s key", k) for k in shipped[:1]]:
        if bare(key) is None:
            return [f"{what} isn't one Ed25519 public key (ssh-ed25519 AAAA…, a comment after it at most)"]
    if shipped and bare(shipped[0]) == bare(declared):
        return []
    return [f"index.toml declares [signing] key {bare(declared)[:40]}…, but {platform} doesn't record it for {index.get('name')}: "
            "a Paperboat without it would refuse this index. Ship the key in a paperboat release first."]


def main(argv: list[str]) -> int:
    opts = dict(zip(argv[1::2], argv[2::2]))
    if len(argv) % 2 != 1 or not set(opts) <= {"--base", "--platform", "--paperboat"}:
        print(__doc__.splitlines()[0], file=sys.stderr)
        return 2
    root = Path(argv[0])
    paperboat = opts.get("--paperboat")
    bad = layout(root) + manifests(root, paperboat) + pins(root) + plugins(root) + examples(root) + apps(root, paperboat) + runtimes(root, paperboat) + departures(root, opts.get("--base")) + (rewritten(root, opts["--base"]) + says_too_little(root, opts["--base"]) if "--base" in opts else [])
    bad += unreleased_key(root, Path(opts["--platform"])) if "--platform" in opts else []
    print(*bad, sep="\n", file=sys.stderr) if bad else print("index ok")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
