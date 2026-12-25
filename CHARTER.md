# The open-core charter

Paperboat and every Paperboat app are free to use. paperboatlab sells paid packages and services, and only paperboatlab
sells packages (pb#252, pb#262). This charter says what stays open and free. It binds paperboatlab, and it holds for
every version of Paperboat that ships it.

1. **The core is open.** The core stays under the GPL-3.0:
   - this repository: the `paperboat` CLI, `paperboatd`, the runtimes, the Launcher and the terminal UI;
   - paperboatlab's apps: Simplicial, Articula, Julix and Malachite;
   - the UI kit, paperboat-ui.

   A licence exception may be added so that paperboatlab's paid packages can be closed plugins. It will never be
   used to close the core.
2. **Using Paperboat is free.** Every app and the core are free to use, for any work; no tier ever gates using an app.
   paperboatlab sells paid packages and services (for example specialised toolkits, codegen targets, cloud sync and
   live collaboration).
3. **Free stays free.**
   - Nothing that is free today becomes paid later: no feature, command, app, toolkit or package.
   - A free package never needs an account, a sign-in or a network check.
4. **Anyone can publish free packages; only paperboatlab sells.**
   - Anyone can publish free packages to the default index. Review is for safety and correctness, not for
     competition.
   - Anyone can run their own index, a git repository or a folder, and Paperboat uses it like the default one.
   - Paid packages come only from paperboatlab. No one else publishes or sells paid packages through Paperboat.
5. **The formats are open.** Each is documented when it ships, and anyone may implement it:
   - the package format, in the guide's page [The package file](docs/develop/packages.md) (pb#253);
   - the index format, with the index (pb#256);
   - the licence token, with paid packages (pb#262).
6. **The low-level way stays.** Adding one toolkit, runtime package or Modelica library directly, from a folder, git
   or a file, without a package or an index, stays a first-class, documented part of Paperboat: `paperboat addon`
   (pb#254), with `paperboat toolkit install` and `paperboat package add` as its older words.
7. **Paying never breaks your work.**
   - **Offline:** a licence works offline.
   - **Grace:** when it can't be renewed, it keeps working for a grace period of at least 30 days.
   - **What you keep:** you keep the versions released while you paid.
   - **No breakage:** a missing licence never stops a running simulation, never touches your files, and never
     keeps a file from opening; the file opens and says what it needs.
8. **No DRM in the open core.** The CLI and the daemon carry licences and never enforce them. A paid package checks
   its own licence, so the open code holds nothing to strip and no secret.
9. **Your files are yours.** Every file format Paperboat writes stays documented and readable without a paid
   package.

This charter can gain guarantees at any time. Changing or removing one takes a public issue and six months' notice
before a release that ships the change.
