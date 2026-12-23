# Building from source

What you need to build the platform and check it from a checkout. The full list, with the other repositories, is in [docs/building.md](https://github.com/paperboatlab/paperboat/blob/main/docs/building.md).

## Toolchain

| Tool | Version |
| --- | --- |
| Git, with an SSH key on GitHub | any |
| Node.js and npm | 22.18 or newer |
| CMake | 3.25 or newer |
| Ninja | any |
| C++20 compiler | GCC 14 or newer on Linux; Xcode 16.3 or newer on macOS |
| Python 3 | 3.11 or newer |
| Podman or Docker | rootless, to run runtimes |

Julia, Python and OpenModelica are not needed: they run in containers. CMake downloads the C++ libraries on the first configure, which needs the network.

## Build and test

```sh
scripts/build.sh          # cmake and ninja into build/
scripts/test.sh           # unit and command line tests, no podman
scripts/container-test.sh # tests against rootless podman
```

`scripts/README.md` describes every script.

## See also

- [Architecture](architecture.md)
