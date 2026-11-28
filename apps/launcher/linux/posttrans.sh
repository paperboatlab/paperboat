#!/bin/sh
# An update runs the old package's %postun after the new one's %post, and electron-builder's %postun removes
# /usr/bin/paperboat-launcher even then: the CLI then finds no Launcher and opens apps in the browser. %posttrans
# runs last, so the link is made again here (the same as %post makes it).
if type update-alternatives >/dev/null 2>&1; then
  update-alternatives --install /usr/bin/paperboat-launcher paperboat-launcher /opt/paperboat-launcher/paperboat-launcher 100 ||
    ln -sf /opt/paperboat-launcher/paperboat-launcher /usr/bin/paperboat-launcher
else
  ln -sf /opt/paperboat-launcher/paperboat-launcher /usr/bin/paperboat-launcher
fi
