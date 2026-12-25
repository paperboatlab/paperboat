#!/bin/sh
# paperboat-cli, before it is erased (rpm's %preun: $1 is 0; deb's prerm: remove; not on an upgrade): every
# user's installed apps go with it.
# Their servers stop, the apps and their desktop entries are removed (`paperboat app uninstall --all`), and the
# user's paperboatd stops. The service that shares their hubs stops and no longer starts with the computer. Projects,
# hubs and settings stay in each home.
# ponytail: finds apps under the default ~/.local/share/paperboat; a user's own PAPERBOAT_HOME isn't seen here.
[ "$1" = 0 ] || [ "$1" = remove ] || exit 0
getent passwd | while IFS=: read -r user _ uid _ _ home _; do
  [ "$uid" -ge 1000 ] 2>/dev/null || [ "$uid" = 0 ] || continue
  # runuser sets no XDG_RUNTIME_DIR: without it the CLI looks for the sessions and paperboatd's socket elsewhere. Only
  # one the user has (logged in): else the CLI's own fallback, where a CLI without one put them
  rt="${PAPERBOAT_USER_RUNTIME_DIRS:-/run/user}/$uid"  # the tests' stand-in for /run/user
  if [ -d "$rt" ]; then set -- XDG_RUNTIME_DIR="$rt"; else set --; fi
  # nothing stays shared by a Paperboat that is gone. Only a user with a runtime dir has a systemd to ask
  [ "$#" = 0 ] || runuser -u "$user" -- env HOME="$home" "$@" systemctl --user disable --now paperboat-share.service >/dev/null 2>&1 || :
  # the rest is for who has apps
  [ -d "$home/.local/share/paperboat/apps" ] || continue
  runuser -u "$user" -- env HOME="$home" "$@" /usr/bin/paperboat app uninstall --all >/dev/null 2>&1 || :
  runuser -u "$user" -- env HOME="$home" "$@" /usr/bin/paperboat daemon stop >/dev/null 2>&1 || :
done
exit 0
