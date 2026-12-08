<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset=".github/readme/banner-dark.webp">
    <img src=".github/readme/banner-light.webp" width="248" alt="Paperboat">
  </picture>
</h1>

The Paperboat platform: the `paperboat` CLI, the per-user runtime daemon `paperboatd`, and (soon) the
Paperboat Launcher. It runs the language runtimes the Paperboat apps need (Julia, Python,
OpenModelica) from pinned, isolated container images, with a native fallback. The apps themselves
(Simplicial, Articula, Julix) live in their own repositories.

**Install:** [packages, channels and known limitations](https://paperboatlab.org/paperboat/user/install.html) ·
**Docs:** <https://paperboatlab.org/paperboat/> (the user and technical manuals, from [docs/](docs/index.rst)) ·
**Design:** [ARCHITECTURE.md](ARCHITECTURE.md) · **Protocols:** [docs/control.md](docs/control.md)
(apps ↔ daemon), [docs/runtime.md](docs/runtime.md) (apps ↔ runtimes), [docs/apps.md](docs/apps.md) (paperboat ↔ app servers)

**Docs fixes after a release:** the site's default docs come from the `release` branch: the latest release tag,
plus docs fixes for it. A fix for the released version is a PR against `release`, and lands on `main` too. Docs for
what is on `main` but not released stay on `main`, and no code goes on `release`. At each release, `release` moves to
the new tag. The routine: [Release branches](https://github.com/paperboatlab/paperboatlab.github.io#release-branches-docs-fixes-after-a-release).

## Layout

```text
include/paperboat/   the runtime manager's API (manifest, catalog, policy, backend, manager, control)
src/lib/             its implementation
src/daemon/          paperboatd
src/cli/             paperboat and its command registry (commands.toml)
apps.toml            the app registry (empty for now)
toolkits.toml        the toolkit registry (simplicial-toolkit-*)
runtimes/            the shipped runtimes: runtime.toml and lib/ (the runtime library) each
images/              the runtime images' recipe and versions (published by CI to ghcr.io)
cmake/               the installed CMake package's config
tests/               unit tests, and container tests against real podman
```

## Build

What to install first, and every repository's checks: [docs/building.md](docs/building.md).

```sh
scripts/build.sh                           # cmake and ninja into build/, through ccache if installed
scripts/test.sh                            # unit, and the CLI against its registry
scripts/sandbox.sh ../pb-sandbox scripts/container-test.sh   # needs podman; a private store, never yours
```

What CI runs, as scripts you can run the same way: [scripts/README.md](scripts/README.md).

## Run

```sh
./build/paperboat help                     # every command (src/cli/commands.toml)
./build/paperboat runtimes                 # runtimes and where they can run
./build/paperboat package add python six                   # yours, in every folder; pulls the image if missing
./build/paperboat package add omc Modelica                  # Modelica libraries are omc's packages
./build/paperboat package search julia plots                 # Julia's General registry
./build/paperboat runtime ps
./build/paperboat example list --app simplicial           # paperboat-examples; example open <id> opens one where it is, example copy <id> --to <folder> copies it
```

`paperboat` starts `paperboatd` on demand; `paperboat daemon stop` stops it. After an upgrade, a `paperboatd` of the version before is restarted when nothing runs in it.

## Packages

`cd build && cpack -G RPM` or `cpack -G DEB` (Linux), or `cpack -G productbuild` (macOS) makes `paperboat-cli` (the CLI,
the daemon, runtimes, registries) and `paperboat-devel` (headers, library, `find_package(paperboat)`);
the CLI requires devel. CI builds rpm and deb x86_64 and macOS arm64, and the Launcher's rpm, deb and dmg ([package.yml](.github/workflows/package.yml)).

On macOS the pkg and the dmg aren't notarized yet, so Gatekeeper quarantines them when downloaded: clear that before
opening them (the Launcher's app, once copied out of the dmg, too), or macOS says they can't be opened or are damaged.

```sh
xattr -d com.apple.quarantine ~/Downloads/paperboat-*.pkg ~/Downloads/paperboat-launcher-*.dmg
xattr -dr com.apple.quarantine /Applications/paperboat-launcher.app
```

## License

GPL-3.0 (see LICENSE). Paperboat and every app are free to use; paperboatlab sells paid packages and services, and only paperboatlab sells packages. What stays open and free: [CHARTER.md](CHARTER.md).
