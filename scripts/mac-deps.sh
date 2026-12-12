#!/bin/bash
# Install what building Paperman on a Mac needs, for CI, and tell the
# later steps where Qt is: QT_PREFIX goes in $GITHUB_ENV and Qt's bin
# directory in $GITHUB_PATH
#
#    scripts/mac-deps.sh [--tools]
#
# --tools adds Poppler's command-line tools and Ghostscript, which only the
# server tests use. Poppler's library, with the Qt bindings, is built
# separately, since Homebrew's has none.
#
# Homebrew has made no packages for Intel Macs since September 2026, and
# building Qt from source takes longer than a CI job may run. So on an
# Intel Mac, Qt comes from qt.io through aqtinstall, and Homebrew builds
# only the few small libraries the runner does not already have. Poppler's
# tools are then those of the Poppler built for its Qt bindings, and there
# is no pdftocairo or Ghostscript: the tests which need them skip.

set -e

qt_version=6.12.1
tools=
[ "$1" = --tools ] && tools=1

# the runner's own Python, from python.org, has links such as
# bin/idle3.15 which stop Homebrew linking the Python that a dependency
# brings in, so drop them
sudo find /usr/local/bin -lname '*/Python.framework/*' -delete

libs="podofo libtiff jpeg-turbo libusb pkgconf cmake ninja openjpeg
      little-cms2 fontconfig autoconf automake libtool gettext
      autoconf-archive"

if [ "$(uname -m)" = arm64 ]; then
   brew install qt $libs ${tools:+poppler ghostscript}
   prefix=$(brew --prefix qt)
else
   # build only what is missing, as the runner's Homebrew knows it, rather
   # than updating what is there, which is built from source too
   export HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_INSTALL_UPGRADE=1
   brew install $libs
   python3 -m pip install --break-system-packages -q aqtinstall==3.3.0
   python3 -m aqt install-qt -O "$HOME/Qt" mac desktop $qt_version \
      clang_64 -m qtscxml
   prefix=$HOME/Qt/$qt_version/macos
fi

echo "QT_PREFIX=$prefix" >> "$GITHUB_ENV"
echo "$prefix/bin" >> "$GITHUB_PATH"
