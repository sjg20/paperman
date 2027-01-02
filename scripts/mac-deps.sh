#!/bin/bash
# Install what building Paperman on a Mac needs, for CI, and tell the
# later steps where it is: QT_PREFIX and MAC_DEPS, where anything built
# here goes, in $GITHUB_ENV, and Qt's bin directory in $GITHUB_PATH
#
#    scripts/mac-deps.sh [--tools]
#
# --tools adds Poppler's command-line tools and Ghostscript, which only the
# server tests use. Poppler's library, with the Qt bindings, is built
# separately, since Homebrew's has none.
#
# Homebrew has made no packages for Intel Macs since September 2026, and
# building Qt from source takes longer than a CI job may run. So on an
# Intel Mac, Qt comes from qt.io through aqtinstall. Homebrew builds
# anything else from source too, updating whatever it depends on, which
# for PoDoFo and OpenJPEG takes over an hour, so those two are built here
# into MAC_DEPS, from the libraries the runner has, and QtKeychain with
# them, which has to be built with the same Qt. The workflows keep
# MAC_DEPS in their cache, so they are built once for each version of
# this script. Poppler's tools are then those of the Poppler built for
# its Qt bindings, and there is no pdftocairo or Ghostscript: the tests
# which need them skip.

set -e

qt_version=6.12.1
podofo_version=1.1.3
openjpeg_version=2.5.4
qtkeychain_version=0.18.0
deps=$HOME/macdeps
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
   brew install qt qtkeychain $libs ${tools:+poppler ghostscript}
   prefix=$(brew --prefix qt)
else
   # the runner has the rest, and these two need nothing it lacks
   export HOMEBREW_NO_AUTO_UPDATE=1 HOMEBREW_NO_INSTALL_UPGRADE=1
   brew install automake autoconf-archive

   prefix=$HOME/Qt/$qt_version/macos
   if [ ! -d "$prefix" ]; then
      python3 -m pip install --break-system-packages -q aqtinstall==3.3.0
      python3 -m aqt install-qt -O "$HOME/Qt" mac desktop $qt_version \
         clang_64 -m qtscxml
   fi

   # build a CMake project from a release on GitHub into $deps, once
   #
   # \param $1  its name
   # \param $2  the URL of its source
   # rest       its options
   build () {
      local name=$1 url=$2 src
      shift 2

      [ -f "$deps/.$name" ] && return
      src=$(mktemp -d)
      curl -sSL "$url" | tar xz -C "$src" --strip-components 1
      cmake -S "$src" -B "$src/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
         -DCMAKE_INSTALL_PREFIX="$deps" -DCMAKE_INSTALL_NAME_DIR="$deps/lib" \
         -DCMAKE_PREFIX_PATH="$(brew --prefix openssl@3);$(brew --prefix)" \
         "$@"
      ninja -C "$src/build" install
      touch "$deps/.$name"
   }

   build openjpeg https://github.com/uclouvain/openjpeg/archive/refs/tags/v$openjpeg_version.tar.gz \
      -DBUILD_CODEC=OFF -DBUILD_STATIC_LIBS=OFF
   build podofo https://github.com/podofo/podofo/archive/refs/tags/$podofo_version.tar.gz \
      -DPODOFO_BUILD_LIB_ONLY=TRUE
   build qtkeychain https://github.com/frankosterfeld/qtkeychain/archive/refs/tags/$qtkeychain_version.tar.gz \
      -DBUILD_WITH_QT6=ON -DBUILD_TRANSLATIONS=OFF \
      -DCMAKE_PREFIX_PATH="$prefix"
fi

echo "QT_PREFIX=$prefix" >> "$GITHUB_ENV"
echo "MAC_DEPS=$deps" >> "$GITHUB_ENV"
echo "$prefix/bin" >> "$GITHUB_PATH"
