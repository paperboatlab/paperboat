# The open-core charter

Paperboat is open source, and some Paperboat packages will be paid (pb#252, pb#262). This charter says what stays
open and free whatever is sold. It binds paperboatlab, and it holds for every version of Paperboat that ships it.

1. **The core is open.** The core stays under the GPL-3.0:
   - this repository: the `paperboat` CLI, `paperboatd`, the runtimes, the Launcher and the terminal UI;
   - paperboatlab's apps: Simplicial, Articula, Julix and Malachite;
   - the UI kit, paperboat-ui.

   A licence exception may be added so that others can sell closed plugins. It will never be used to close
   the core.
2. **The formats are open.** Each is documented when it ships, and anyone may implement it:
   - the package format, in the technical manual's Packages page (pb#253);
   - the index format, with the index (pb#256);
   - the licence token, with paid packages (pb#262).
3. **Free stays free.**
   - Nothing that is free today becomes paid later: no feature, command, app, toolkit or package.
   - A free package never needs an account, a sign-in or a network check.
4. **Anyone can publish.**
   - Free packages can go into the default index; review is for safety and correctness, not for competition.
   - Anyone can run their own index, a git repository or a folder, and Paperboat uses it like the default one.
5. **The low-level way stays.** Adding one toolkit, runtime package or Modelica library directly, from a folder, git
   or a file, without a package or an index, stays a first-class, documented part of Paperboat. Today that is
   `paperboat toolkit install` and `paperboat package add`, and from pb#254 the `paperboat addon` commands.
6. **Paying never breaks your work.**
   - **Offline:** a licence works offline.
   - **Grace:** when it can't be renewed, it keeps working for a grace period of at least 30 days.
   - **What you keep:** you keep the versions released while you paid.
   - **No breakage:** a missing licence never stops a running simulation, never touches your files, and never
     keeps a file from opening; the file opens and says what it needs.
7. **No DRM in the open core.** The CLI and the daemon carry licences and never enforce them. A paid add-on checks
   its own licence, so the open code holds nothing to strip and no secret.
8. **Your files are yours.** Every file format Paperboat writes stays documented and readable without a paid
   package.

This charter can gain guarantees at any time. Changing or removing one takes a public issue and six months' notice
before a release that ships the change.
