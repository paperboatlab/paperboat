> [!NOTE]
> Versions before 1.0.0 are pre-release software and may change.

<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset=".github/readme/banner-dark.webp">
    <img src=".github/readme/banner-light.webp" width="288" height="77" alt="Paperboat">
  </picture>
</h1>

The Paperboat platform: the Launcher, the `paperboat` command line and its terminal UI, and
`paperboatd`, the per-user daemon that runs the language runtimes the Paperboat apps need (Julia,
Python, OpenModelica) from pinned, isolated container images, or natively. The apps themselves
(Simplicial, Articula, Julix, Malachite) live in their own repositories.

## Build, test and run

What to install first: [docs/building.md](docs/building.md).

```sh
scripts/build.sh          # cmake and ninja into build/
scripts/test.sh           # the unit and CLI tests
./build/paperboat help    # every command
```

The container tests, the TypeScript packages and what CI runs: [docs/building.md](docs/building.md)
and [scripts/README.md](scripts/README.md).

## Where to go next

- **Using Paperboat:** the [guide](https://paperboatlab.org/docs/paperboat/) and how to
  [install it](https://paperboatlab.org/docs/paperboat/next/guides/install/).
- **Working on the code:** [ARCHITECTURE.md](ARCHITECTURE.md), the map of this repository and where
  to make a change; then the guide's [pages for developers](https://paperboatlab.org/docs/paperboat/next/develop/)
  (from [docs/](docs/index.md), a Malachite hub).
- **The protocols:** [docs/control.md](docs/control.md) (apps and the daemon),
  [docs/runtime.md](docs/runtime.md) (apps and runtimes), [docs/apps.md](docs/apps.md) (Paperboat
  and app servers).
- **Writing the docs:** [docs/develop/writing-docs.md](docs/develop/writing-docs.md); check them with
  `malachite hub site docs out --check` and `node scripts/docs-offline.ts out` (CI's `docs` job).

## License

GPL-3.0 (see [LICENSE](LICENSE)). What stays open and free: [CHARTER.md](CHARTER.md).
