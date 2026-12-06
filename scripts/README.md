# scripts

What CI runs, runnable locally with the same flags. Builds and tests are niced (`nice -n 15`) and use two jobs
unless `JOBS` says otherwise (CI sets `JOBS=4`). A build goes through ccache when it is installed.

| script | what | when |
| --- | --- | --- |
| `build.sh [<cmake args>]` | configure and build paperboat and its tests into `build` (`BUILD_DIR`, `BUILD_TYPE=Debug`) | first |
| `test.sh [<catch2 args>]` | the unit and CLI tests, no podman, in a sandbox (`sandbox.sh --`) | after `build.sh` |
| `sandbox.sh <dir> <command>...` | a command against a private podman store, `PAPERBOAT_RUNTIME_DIR`, `PAPERBOAT_HOME`, `XDG_DATA_HOME`, `XDG_STATE_HOME`, `XDG_CONFIG_HOME`, `TMPDIR` and `HOME` (new hubs' `~/Documents/paperboat`, `XDG_DOCUMENTS_DIR`) under `<dir>`, and its own `XDG_RUNTIME_DIR` in `/run/user/<uid>/pb-sandbox` | around every script that runs podman or paperboatd; they refuse to run without it. `sandbox.sh -- <command>`: the sandbox you are in, else this checkout's own in `~/.cache/pbs/<id>` (`npm test` of the client, the Launcher's e2e) |
| `sandbox-test.sh` | the guard's own test: with nothing set, `--check` refuses and `--` makes a sandbox where nothing is yours | CI; after a change to `sandbox.sh` |
| `container-test.sh [<catch2 args>]` | the container tests against rootless podman, in the sandbox you are in or this checkout's own (`sandbox.sh --`); run directly or by ctest, the binary refuses outside one | after `build.sh` |
| `podman-images.sh save\|load <tar>` | the runtimes' images (`runtimes/*/runtime.toml`, not a disabled one's) to or from one archive | CI's image cache; locally, to fill a fresh sandbox without pulling |
| `check_toolkits.py [<toolkits.toml>]` | each optional toolkit's `blocks` in `toolkits.toml` is what its repository ships, less Simplicial's built-ins, and each `[toolkits.commits]` pin is what its tag points at (clones Simplicial at `SIMPLICIAL_REF`, default `main`, and each toolkit); prints the right list when not | CI, on every pull request; after a change to `toolkits.toml` |
| `index_from_toolkits.py <toolkits.toml> <folder> [--name <index>]` | every optional toolkit as a free Paperboat package in an index: one `packages/<name>/<version>.toml` per pinned tag (a `toolkit` add-on at that commit, its `blocks` as `provides`, its `needs` as dependencies), and `index.toml` (pb#256) | making or refreshing the package index from `toolkits.toml` |
| `check_index.py <index folder> [--base <git rev>] [--platform <indexes.toml>]` | every add-on's pinned git source is still what its tag points at; with `--base`, no entry that existed at that revision changed (a published version is never rewritten); with `--platform`, a declared `[signing]` key is the one that paperboat release records (pb#256) | the index's CI, on pull requests and pushes |
| `toolkits_from_index.py <index folder> [toolkits.toml]` | toolkits.toml's optional toolkits from the index: newest version's description, repo, needs and blocks, every version's tag and commit; the header and base entry kept (pb#256) | after publishing a toolkit release in paperboat-index; CI checks toolkits.toml matches, for one release |
| `sign_index.py <index folder> <private key file>` | raises `index.toml`'s `serial` (replays are refused), writes `SHA256SUMS` (index.toml and every entry) and `SHA256SUMS.sig` (`ssh-keygen -Y sign -n paperboat-index`); a link is refused (pb#256) | the index's CI, with its `INDEX_SIGNING_KEY` secret |
| `lint-workflows.sh [<workflow>...]` | lint `.github/workflows/*.yml`: every `uses:` pinned to a commit SHA, then actionlint when installed, else a YAML parse | CI, on every pull request; before you push a workflow change |
| `macos-finder-engines.sh [<paperboat>]` | macOS: `paperboat` with launchd's PATH (as from the Finder) finds Homebrew's podman, installed when missing | CI's macos-arm, after the pkg installs |
| `macos-pkg-upgrade.sh <pkg>` | macOS: the pkg installs over the newest release's and over the last with a plain `0.2.0` receipt: `paperboat --version` and `pkgutil` say its version | CI's macos-arm |
| `macos-launcher-update.sh <pkg> <dmg>` | macOS: `paperboat update --install` replaces the newest release's Launcher app with the dmg's (a `file://` release, sudo for the password prompt) | CI's macos-launcher-arm |
| `install-test.sh [<tag>]` | a release's packages (default: the newest beta) installed on this fresh system as `docs/user/install.rst` says, then a first run: `--version`, the daemon, `app install` of each app on the beta channel, an example opened without a window, the Launcher; a table of the steps. `INSTALL_TEST_FROM=<tag>\|previous`: that release installed first, so the install is an upgrade | CI's install-test, after every release; locally only on a throwaway machine (it installs packages) |
| `install-test-container.sh <image> [<tag>]` | `install-test.sh` in a fresh container (`fedora:40`, `ubuntu:24.04`, …); runtimes native, podman not covered | CI's install-test; locally under `scripts/sandbox.sh` |
| `changed.sh <name>=<paths>...` | whether a group of paths changed since the base (`BASE`), as `<name>=true\|false` | CI: the container tests run on a pull request only when the daemon, runtimes or containers changed |

A sandbox keeps its images between runs: reuse the same `<dir>`, outside `/tmp`.
