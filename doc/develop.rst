Development
===========

This guide covers building paperman from source and working on the codebase.

Prerequisites
-------------

The quickest way to set up a build environment is::

   make setup

This installs all Debian packages, the Flutter SDK, Java JDK and the
Android SDK.  For a lighter install that only covers the Qt5/C++ desktop
app and server::

   scripts/setup.sh --qt

The full list of what the script installs is documented in
``scripts/setup.sh``.  The manual steps are shown below for reference.

Qt5/C++ dependencies (desktop app + server):

.. code:: bash

   sudo apt-get install -y \
     build-essential qt5-qmake qtbase5-dev qtbase5-dev-tools \
     libqt5sql5-sqlite libqt5svg5-dev libpoppler-qt5-dev libpodofo-dev \
     qtkeychain-qt5-dev \
     libtiff-dev libjpeg-dev libsane-dev zlib1g-dev \
     libsodium-dev gocryptfs \
     imagemagick tesseract-ocr tesseract-ocr-eng

Qt6/C++ dependencies (alternative to Qt5):

.. code:: bash

   sudo apt-get install -y \
     build-essential qmake6 qt6-base-dev qt6-base-dev-tools \
     libqt6sql6-sqlite libpoppler-qt6-dev libpodofo-dev \
     qt6-scxml-dev libqt6statemachine6 qt6-svg-dev \
     qtkeychain-qt6-dev \
     libtiff-dev libjpeg-dev libsane-dev zlib1g-dev \
     libsodium-dev gocryptfs \
     imagemagick tesseract-ocr tesseract-ocr-eng

Python packages for demo-asset generation and documentation:

.. code:: bash

   sudo apt-get install -y \
     python3-reportlab python3-pil python3-numpy poppler-utils \
     python3-sphinx python3-sphinx-rtd-theme

Flutter app (Android + Linux desktop) additionally needs the Flutter SDK,
Java 21 and several Linux desktop libraries.  See ``scripts/setup.sh`` for
the full details.

Building
--------

Generate the qmake Makefile and build with Qt5:

.. code:: bash

   qmake "CONFIG+=test" paperman.pro
   make

Or with Qt6:

.. code:: bash

   qmake6 "CONFIG+=test" paperman.pro -o Makefile.qt6
   make -f Makefile.qt6

The ``CONFIG+=test`` flag compiles in the built-in test suites.  Without it
the ``-t`` option is not available.

The top-level ``GNUmakefile`` wraps the qmake-generated ``Makefile`` and adds
extra targets.  GNU make picks it up automatically, so a plain ``make`` in the
project root builds everything including the server, Flutter app and Sphinx
documentation.  Run ``make help`` to list all targets.

Project Layout
--------------

::

   *.cpp / *.h           Desktop app sources (Qt Widgets)
   test/                 Test sources and generated test data
   scripts/              Helper scripts (test-file generation, etc.)
   doc/                  Sphinx documentation
   app/                  Flutter mobile app
   paperman.pro          Qt project file (desktop app)
   paperman-server.pro   Qt project file (search server)
   GNUmakefile           Top-level build wrapper

Key Source Files
~~~~~~~~~~~~~~~~

``desktopmodel.cpp``
   Central model that manages the stack/page tree shown in the GUI.

``file.cpp``, ``filemax.cpp``, ``filepdf.cpp``, ``filejpeg.cpp``
   File-format backends.  ``File`` is the abstract base; the subclasses
   handle .max, .pdf and .jpg respectively.

``dirmodel.cpp``
   Directory tree model for the left-hand panel.

``desktopundo.cpp``, ``dmop.cpp``, ``dmuserop.cpp``
   Undo/redo framework and desktop-model operations.

``searchserver.cpp``
   Embedded HTTP server for the REST API.

``activitylog.cpp``
   The record of what is done to the papers in a repository (see
   :doc:`activity-log`).

``searchindex.cpp``
   SQLite FTS5 index of the text on the stacks' pages, used by the
   desktop, the command line and the server (see :doc:`text-search`).

Testing
-------

See :doc:`testing` for full details on running and writing tests.

Quick reference:

.. code:: bash

   # Run all suites
   QT_QPA_PLATFORM=offscreen ./paperman -t

   # Run a single suite
   QT_QPA_PLATFORM=offscreen ./paperman -t TestOps

   # List available suites
   ./paperman -t list

   # Generate test files (also done automatically by 'make test')
   make test-setup

Test suites live in ``test/`` and are registered in ``test/suite.cpp``.  Each
suite is a ``QObject`` subclass using the Qt Test framework (``QCOMPARE``,
``QVERIFY``, etc.).  Test data files are generated at build time by
``scripts/make_test_files.py`` and are not tracked in git.

Chasing a Crash
---------------

The desktop app is built with the frame pointer kept, so a crash inside
a library which has no symbols of its own - the JPEG library, say -
still gives a stack saying where it was called from.  If the stack is
nonsense anyway, something has written past the end of what holds it,
and the way to find that is the address sanitiser::

   make asan
   ./build-asan/paperman --log ~/paperman.log

That build stops at the moment something is written where it should not
be and says what and where, rather than crashing some time later
somewhere else.  It is slower and uses more memory, so it is for
chasing a fault rather than for scanning a stack of paper.  The test
suite runs under it too::

   QT_QPA_PLATFORM=offscreen \
   ASAN_OPTIONS=detect_leaks=0:max_free_fill_size=67108864:free_fill_byte=85 \
      ./build-asan/paperman -t

The fill makes the sanitiser overwrite memory as it is freed. It only
checks paperman's own code, so memory freed while a library such as the
JPEG library is still reading it goes unnoticed, and the library reads
back what was there; overwritten, it reads nonsense, and the page it was
decoding comes out wrong where a test can see it.

``--log FILE`` collects everything paperman would have written to the
terminal, including what the scanner back end says and the text of any
dialog the user was shown, which is worth having when a crash follows
something going wrong earlier.  ``--sane-debug LEVEL`` adds the back
end's own account of every command and answer; 15 is enough to see the
shape of a scan and 30 to see the data.

An error often says only that something is missing, not which part of
paperman went looking for it.  ``PAPERMAN_ERR_TRACE=1`` follows each
error with the stack which made it, whether or not the log is on::

   PAPERMAN_ERR_TRACE=1 ./paperman --log ~/paperman.log

   **Error: Cannot open file '/vid/homepaper/' (in Filejpegpage::load)
      Filejpegpage::load(QString const&) [paperman]
      Filejpeg::loadPage(int, QImage&) [paperman]
      Filejpeg::getImage(int, bool, QImage&, ...) [paperman]

The names come from the dynamic symbol table, which the desktop app is
linked to keep; a frame with no name is one the compiler made up, and
``addr2line -f -C -e paperman <address>`` says where it is.

Crash reports
~~~~~~~~~~~~~

Paperman and Paperman Viewer each catch a crash and write a report, which
is offered to the user the next time the program starts, or sent without
asking if the user has chosen that (see :doc:`troubleshooting`).
``crashreport.cpp`` writes it; ``crashsend.cpp`` and ``crashdialog.cpp``
offer and send it. The report gives each place in the stack as a module
and an offset into it::

   crash: access violation (0xc0000005) reading 0x10 at paperman.exe+0x2f1a3c
   stack:
     0 paperman.exe+0x2f1a3c
     1 paperman.exe+0x2e0b11
     2 Qt6Core.dll+0x1c4d2e

``scripts/crash-read.py`` fills in the function and line of each place in
Paperman's own programs, given the programs as built, before they are
stripped::

   scripts/crash-read.py crash-20261209-101112-4321.txt paperman.exe

A release keeps these in an archive beside its downloads, named
``paperman-VERSION-windows-x64-debug.zip`` and so on; see
:doc:`releasing`. The ``built:`` line of a Windows report gives the time
the program was linked, which tells one build of a version from another.
For a Windows build, set ``ADDR2LINE`` to an addr2line which reads Windows
programs, such as MSYS2's or ``x86_64-w64-mingw32-addr2line``.

On Windows a minidump is written beside the report, and sent only if the
user agrees. It holds every thread's stack, which gdb or WinDbg can show.

To try it out, set ``PAPERMAN_CRASH_TEST`` and the program crashes as
soon as it has set up the reports: ``segv`` reads from a bad address,
``abort`` aborts, ``throw`` throws an exception which nothing catches and
``thread`` crashes in another thread. ``PAPERMAN_CRASH_DIR`` puts the
reports somewhere else.

Build Targets
-------------

The most useful targets during development:

.. code:: bash

   make setup             # Install all build dependencies
   make paperman          # Build the desktop app only
   make test              # Build and run all tests (includes test-setup)
   make test-setup        # Generate test files without running tests
   make app-test          # Run Flutter widget tests
   make docs              # Build the Sphinx documentation
   make clean             # Remove all build artefacts

Continuous Integration
----------------------

A GitHub Actions workflow (``.github/workflows/ci.yml``) runs on every push
to ``master`` and on pull requests.  It has four parallel jobs:

**qt** — Desktop app, server and C++ tests (Qt5)
   Installs Qt5/C++ dependencies, builds ``paperman`` and
   ``paperman-server``, generates test data, then runs the Qt unit tests,
   page-fetch integration test and parallel conversion test.

**qt6** — Desktop app, server and C++ tests (Qt6)
   Same as **qt** but builds against Qt6 instead of Qt5.

**flutter** — Flutter app and widget tests
   Sets up Java 21 and Flutter 3.41.1, generates demo assets, runs
   ``flutter analyze`` and ``flutter test``, then builds a release APK
   and uploads it as a build artefact.

**docs** — Sphinx documentation
   Installs Python 3.12, the Sphinx dependencies from
   ``doc/requirements.txt`` and builds the HTML documentation.

Coding Style
------------

- C++ sources use Qt naming conventions (camelCase for methods, CamelCase
  for classes)
- Indentation is 3 spaces in most files
- Commit messages use present/imperative tense and British spelling


Main Classes
~~~~~~~~~~~~

The display is laid out as follows::

   Mainwindow (QMainWindow)
   +-- Mainwidget (QStackedWidget)
       |
       +-- Page 0: Desktopwidget (QSplitter, horizontal)
       |   |
       |   +-- LEFT: Dirview (QTreeView)
       |   |         Model: Dirmodel
       |   |
       |   +-- MIDDLE: QWidget "group"
       |   |   +-- Toolbar
       |   |   +-- Desktopview (QListView, IconMode)
       |   |       Delegate: Desktopdelegate
       |   |       Model: Desktopmodel via Desktopproxy
       |   |
       |   +-- RIGHT: Pagewidget
       |       +-- Pagetools (toolbar, from pagetools.ui)
       |       +-- QStackedWidget
       |           +-- _splitter (QSplitter, horizontal)
       |           |   |
       |           |   +-- LEFT: Pageview (QListView, IconMode)
       |           |   |         Delegate: Pagedelegate
       |           |   |         Model: Pagemodel
       |           |   |
       |           |   +-- RIGHT: _ocr_split (QSplitter, vertical)
       |           |       +-- TOP: MyScrollArea (big page preview)
       |           |       +-- BOTTOM: OCR area (QTextEdit + Ocrbar)
       |           |
       |           +-- _textframe (annotation/info view)
       |
       +-- Page 1: Pagewidget (single-stack view, used for full-screen)
