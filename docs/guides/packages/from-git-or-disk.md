# Install a package from Git or disk

Not every package is in an index. A colleague may send you a `.pbpkg` file, your group may keep a package in a Git repository, and a package you are writing yourself is a folder. You install all three in the same dialog.

1. Open **Packages** in the Launcher. Press the plus at the end of the tabs and choose **Install from…**.
2. Press **Choose a file…** for a `.pbpkg` file or **Choose a folder…** for a folder, or paste the address of a Git repository.
3. Press **Install**.

If the package needs others that you don't have, Paperboat fetches them from the indexes and installs them first. The package is then under **Installed**, with the tag *unverified*: no index vouches for it.

> [!warning] Install only what you trust
> The code in a package runs on your computer when you use it. Podman keeps Julia and Python code away from most of your files, but blocks for Simplicial are built and run without that protection.

## Name a version of a repository

Put a tag behind the address, after an `@`. Without one you get the newest state of the repository.

```text
https://github.com/mei/lab-tools.git@v1.0.0
```

## Use a terminal

`--from` takes the same three things. This package needs the toolkit `optimization`:

```text
$ paperboat package install --from ~/Downloads/lab-mixers-0.1.0.pbpkg
paperboat: lab-mixers 0.1.0 needs optimization 0.3.0: from the indexes, installed first
…
installed optimization 0.3.0
  toolkit optimization
  …
installed lab-mixers 0.1.0
  subsystem-library lab-mixers
```

## Troubleshooting

| Problem | Cause and fix |
| --- | --- |
| *no paperboat-package.toml in …* | The folder or repository lacks the file that says what the package holds. [[guides/packages/make\|Make a package]] writes one for your files |
| *… needs package …, which isn't installed and can't be fetched* | No index of yours has that package, or an index can't be read now. Ask who made the package where the other one comes from, and install that one first |
| *… is installed · paperboat package remove … first* | You have the package in another version. Remove it, then install this one |
| *could not fetch …* | The address or the tag is wrong, or the repository is private and your Git has no access to it. Try `git clone` with the same address in a terminal |

## See also

- **Topics:** [[guides/packages/make|Make a package]], [[guides/packages/update-remove|Update and remove packages]]
- **Concepts:** [[concepts/packages|Packages and indexes]]
- **Reference:** [[develop/packages|The package file]]
