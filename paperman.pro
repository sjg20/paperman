TEMPLATE = app
LANGUAGE = C++
QT += widgets
QT += printsupport
QT += network
QT += sql
QT += concurrent
# to draw the icons, which are SVGs in the theme's colours
QT += svg

unix:target.path = usr/bin
target.files = paperman
INSTALLS += target

message ("Type 'make' to build paperman")
# To build with testing: qmake CONFIG+=test
# To measure test coverage: scripts/coverage.sh (uses CONFIG+=coverage)

coverage {
    message("Building with gcov coverage instrumentation")
    QMAKE_CXXFLAGS += --coverage -O0
    QMAKE_CFLAGS += --coverage -O0
    QMAKE_LFLAGS += --coverage
}

OCRINCPATH = /usr/local/include/nuance-omnipage-csdk-15.5
OCRLIBPATH = /usr/local/lib/nuance-omnipage-csdk-15.5

CONFIG += qt warn_on
include(werror.pri)
CONFIG -= release
# 'CONFIG -= release' above leaves a debug build, which is what we want
# for the symbols, but it also made the '!debug' below never hold, so
# nothing was ever optimised: every per-pixel pass over a scanned page,
# the coverage and colour counting worst of all, ran several times
# slower than it needed to. Optimise unless we are measuring coverage,
# which needs the unoptimised line numbering
!coverage: QMAKE_CXXFLAGS += -O2

# Keep the frame pointer. Without it a crash inside a library with no
# symbols of its own - the JPEG library, say - gives a stack of
# nonsense, and where it came from is the one thing wanted from a
# crash. It costs a register and a percent or so
QMAKE_CXXFLAGS += -fno-omit-frame-pointer
QMAKE_CFLAGS += -fno-omit-frame-pointer

# Put paperman's own symbols in the dynamic table, so that a stack
# printed by the program itself names the functions on it rather than
# just their addresses
!win32:!wasm: QMAKE_LFLAGS += -rdynamic

#QMAKE_LFLAGS += -static

equals(QT_MAJOR_VERSION, 6) {
  QT += statemachine
  !wasm {
    LIBS += -lpoppler-qt6
    INCLUDEPATH += /usr/include/poppler/qt6
  }
}
equals(QT_MAJOR_VERSION, 5) {
  LIBS += -lpoppler-qt5
  INCLUDEPATH += /usr/include/poppler/qt5
}

# libraries for omnipage
#LIBS += -lkernelapi -Wl,-rpath-link,$$OCRLIBPATH,-rpath,$$OCRLIBPATH

!wasm {
    LIBS += -lpodofo
    LIBS += -ltiff -ljpeg -lz
}

# There is no libsane on Windows: build against the bundled SANE headers
# and a SANE front end for TWAIN scanners. dlsym() is only used to look up
# the optional sane_read_dup() extension, so it goes too
win32 {
    INCLUDEPATH += win32
    SOURCES += win32/twainsane.cpp
    LIBS += -luser32 -lole32 -lshell32
} else:wasm {
    # A browser. There is no scanner library, so build against the bundled
    # SANE headers, with a stand-in which has no scanners. zlib comes with
    # Emscripten; libtiff, which .max pages need, is built for it and
    # found through WASM_SYSROOT. There are no PDF libraries, so PDF
    # stacks are left out (CONFIG_no_pdf)
    # (searched after the system's own headers, as that directory also
    # has stand-ins for Unix headers which Windows lacks)
    QMAKE_CFLAGS += -idirafter $$PWD/win32
    QMAKE_CXXFLAGS += -idirafter $$PWD/win32
    SOURCES += wasm/nosane.cpp
    DEFINES += CONFIG_no_pdf

    # nor can a browser run another program: this stands in for one which
    # can never be started
    HEADERS += wasm/noprocess.h

    # and Qt gives a page there nothing of a reply until it ends, so the
    # server's stream of events is read with the browser's own fetch()
    SOURCES += wasm/eventstream.cpp
    HEADERS += wasm/eventstream.h
    WASM_SYSROOT = $$(WASM_SYSROOT)
    isEmpty(WASM_SYSROOT): error("Set WASM_SYSROOT to where libtiff for the browser is installed")
    INCLUDEPATH += $$WASM_SYSROOT/include
    LIBS += -L$$WASM_SYSROOT/lib -ltiff
    QMAKE_CFLAGS += -sUSE_ZLIB=1
    QMAKE_CXXFLAGS += -sUSE_ZLIB=1
    QMAKE_LFLAGS += -sUSE_ZLIB=1

    # Qt brings its own JPEG library, which the program has to use too, as
    # there can be only one: build with its headers. Emscripten's own is
    # another version, whose structures are a different size, so a page
    # decoded with its headers by Qt's library goes out of bounds
    INCLUDEPATH += $$[QT_INSTALL_HEADERS]/QtJpeg

    # dialogs which wait for an answer, and the loops which wait for the
    # server, stop where they are until something happens, which a browser
    # allows only with this
    QMAKE_LFLAGS += -sASYNCIFY -Os
} else {
    LIBS += -lsane -ldl
}

# keys which the user gives go in the system's password store, through
# QtKeychain. Without it they go in a file which only the user can read
#
# It is a module of Qt on most systems. On a Mac it is not, so look where
# scripts/mac-deps.sh puts it, nor is it with MSYS2, which has it beside Qt.
# KEYCHAIN_DIRS can give other places
KEYCHAIN = qt$${QT_MAJOR_VERSION}keychain
macx: KEYCHAIN_DIRS += $$(MAC_DEPS) $$system(brew --prefix)
win32: KEYCHAIN_DIRS += $$[QT_INSTALL_PREFIX]
qtHaveModule(Qt$${QT_MAJOR_VERSION}Keychain) {
    QT += Qt$${QT_MAJOR_VERSION}Keychain
    DEFINES += CONFIG_keychain
} else {
    for(dir, KEYCHAIN_DIRS): \
        exists($$dir/include/$$KEYCHAIN/keychain.h): KEYCHAIN_DIR = $$dir
    !isEmpty(KEYCHAIN_DIR) {
        INCLUDEPATH += $$KEYCHAIN_DIR/include
        LIBS += -L$$KEYCHAIN_DIR/lib -l$$KEYCHAIN
        DEFINES += CONFIG_keychain
    } else:werror:!wasm {
        # CI installs it, so something is wrong if it cannot be found
        error("QtKeychain is not here")
    } else: message("QtKeychain is not here, so keys are kept in a file")
}

INCLUDEPATH += /usr/local/lib
INCLUDEPATH += $$OCRINCPATH

INCLUDEPATH += /usr/include/podofo

#QMAKE_EXTRA_UNIX_TARGETS += dox
QMAKE_EXTRA_TARGETS += dox

RESOURCES = maxview.qrc

TRANSLATIONS = maxview_en.ts

HEADERS += desktopwidget.h \
   backgrounddialog.h \
   namesdialog.h \
 foldersdialog.h \
   folderlist.h \
   foldersel.h \
   mainwidget.h \
   desk.h \
   desklayout.h \
   measure.h \
   pagewidget.h \
   qscanner.h \
   paperstack.h \
   stackname.h \
   scanformat.h \
   err.h \
   mem.h \
   op.h \
   sliderbox.h \
   scanstatus.h \
   xmlconfig.h \
   desktopmodel.h \
   epeglite.h \
        options.h \
        pscan.h \
        scancontrol.h \
        papersizes.h \
        scannerchooser.h \
        devicesettings.h \
        scanneroptions.h \
        mainwindow.h \
 pagetools.h \
 dirmodel.h \
 dirview.h \
 desktopview.h \
 desktopdetails.h \
 desktopdelegate.h \
 desktopundo.h \
 printopt.h \
 pagemodel.h \
 pageview.h \
 pagedelegate.h \
 utils.h \
 svgicon.h \
 appearance.h \
 iostats.h \
 updatecheck.h \
 crashreport.h \
 crashsend.h \
 help.h \
 crashdialog.h \
 assistant.h \
 claudeapi.h \
 splitdialog.h \
 mailer.h \
 googleauth.h \
 secrets.h \
 gmail.h \
 mailrecord.h \
 maildialog.h \
 ocr.h \
 file.h \
 filemax.h \
 imageadjust.h \
 imagetrim.h \
 pagecover.h \
 pagecrop.h \
 docfacts.h \
 activitylog.h \
 activitydialog.h \
 backgroundwork.h \
 pagefind.h \
 camera.h \
 camerascan.h \
 camerapages.h \
 camerapanel.h \
 filepdf.h \
 fileother.h \
 pdfio.h \
 ocrtess.h \
 ocrpage.h \
 ocrreader.h \
 ocromni.h \
 zip.h \
 zip_p.h \
 zipentry_p.h \
 senddialog.h \
 transfer.h \
    filejpeg.h \
    qlistwidgetitemiterator.h \
    searchindex.h \
    repoindex.h \
    asker.h \
    asktools.h \
    askfiles.h \
    localasksource.h \
    remoteasksource.h \
    serverchanges.h \
    mcpserver.h \
    stackedit.h \
    askpane.h \
    backend.h \
    blockwatch.h \
    clientconf.h \
    fakescanner.h \
    backendstats.h \
    cachedfile.h \
    localbackend.h \
    remotebackend.h

SOURCES += desktopwidget.cpp \
   backgrounddialog.cpp \
   namesdialog.cpp \
 foldersdialog.cpp \
   folderlist.cpp \
   mainwidget.cpp \
   desk.cpp \
   desklayout.cpp \
   maxview.cpp \
   measure.cpp \
   pagewidget.cpp \
   md5.c \
   qscanner.cpp \
   paperstack.cpp \
   stackname.cpp \
   scanformat.cpp \
   err.cpp \
   mem.cpp \
   op.cpp \
   sliderbox.cpp \
   scanstatus.cpp \
   xmlconfig.cpp \
   desktopmodel.cpp \
   epeglite.cpp \
        options.cpp \
        pscan.cpp \
        scancontrol.cpp \
        papersizes.cpp \
        scannerchooser.cpp \
        devicesettings.cpp \
        scanneroptions.cpp \
        mainwindow.cpp \
 pagetools.cpp \
 dirmodel.cpp \
 dirview.cpp \
 desktopview.cpp \
 desktopdetails.cpp \
 desktopdelegate.cpp \
 desktopundo.cpp \
 printopt.cpp \
 pagemodel.cpp \
 pageview.cpp \
 pagedelegate.cpp \
 utils.cpp \
 svgicon.cpp \
 appearance.cpp \
 iostats.cpp \
 updatecheck.cpp \
 crashreport.cpp \
 crashsend.cpp \
 help.cpp \
 crashdialog.cpp \
 assistant.cpp \
 claudeapi.cpp \
 splitdialog.cpp \
 mailer.cpp \
 googleauth.cpp \
 secrets.cpp \
 gmail.cpp \
 mailrecord.cpp \
 maildialog.cpp \
 ocr.cpp \
 dmop.cpp \
 dmuserop.cpp \
 file.cpp \
 filemax.cpp \
 imageadjust.cpp \
 imagetrim.cpp \
 pagecover.cpp \
 pagecrop.cpp \
 docfacts.cpp \
 activitylog.cpp \
 activitydialog.cpp \
 backgroundwork.cpp \
 pagefind.cpp \
 camera.cpp \
 camerascan.cpp \
 camerapages.cpp \
 camerapanel.cpp \
 filepdf.cpp \
 fileother.cpp \
 pdfio.cpp \
 ocrtess.cpp \
 ocrpage.cpp \
 ocrreader.cpp \
 ocromni.cpp \
 zip.cpp \
 senddialog.cpp \
 transfer.cpp \
    filejpeg.cpp \
    qlistwidgetitemiterator.cpp \
    searchindex.cpp \
    repoindex.cpp \
    asker.cpp \
    asktools.cpp \
    askfiles.cpp \
    localasksource.cpp \
    remoteasksource.cpp \
    serverchanges.cpp \
    mcpserver.cpp \
    stackedit.cpp \
    askpane.cpp \
    backend.cpp \
    blockwatch.cpp \
    clientconf.cpp \
    fakescanner.cpp \
    backendstats.cpp \
    localbackend.cpp \
    remotebackend.cpp

# add qtcreator debug macros if we are debugging
#SOURCES += /usr/share/qtcreator/gdbmacros/gdbmacros.cpp

FORMS = mainwindow.ui \
   move.ui \
   presetadd.ui \
   pscan.ui \
   about.ui \
   options.ui \
        printopt.ui \
        pagetools.ui \
        pageattr.ui \
        ocrbar.ui send.ui \
        search.ui \
   toolbar.ui

# The fake scanner, which libsane loads as it does a real scanner's back
# end: the tests drive it, and --fake-scanner offers it beside the real
# ones. See test/fakescan/fakescan.h. It is built in test/fakescan under
# the build directory, where paperman looks for it
linux {
    fakescan.target = test/fakescan/libsane-fakefujitsu.so.1
    fakescan.commands = mkdir -p test/fakescan && cd test/fakescan && \
        $(QMAKE) $$PWD/test/fakescan/fakescan.pro -o Makefile && $(MAKE)
    fakescan.depends = $$PWD/test/fakescan/fakescan.cpp \
        $$PWD/test/fakescan/fakescan.h $$PWD/test/fakescan/fakescan.pro
    QMAKE_EXTRA_TARGETS += fakescan
    PRE_TARGETDEPS += test/fakescan/libsane-fakefujitsu.so.1
}

# Cameras are reached through V4L2, which only Linux has; elsewhere there
# are none, but for the fake one the tests use
linux {
    HEADERS += camera_v4l2.h
    SOURCES += camera_v4l2.cpp
}

# 'make appimage' builds an AppImage, with a build of its own without the
# tests, in build-appimage, and the Qt this is built with
linux {
    appimage.commands = QMAKE=$(QMAKE) $$PWD/scripts/appimage.sh
    QMAKE_EXTRA_TARGETS += appimage
}

test {
   # only the tests use this; it also makes a console program on Windows,
   # which opens a console window beside paperman's own
   QT += testlib

   # a customer's papers kept encrypted by the server: Linux only, as it
   # needs FUSE, and libsodium for the keys
   linux {
      DEFINES += HAVE_VAULT
      CONFIG += link_pkgconfig
      PKGCONFIG += libsodium
      SOURCES += keywrap.cpp vault.cpp vaultserver.cpp test/test_vault.cpp
      HEADERS += keywrap.h vault.h vaultserver.h test/test_vault.h
   }
   SOURCES += test/test_utils.cpp \
      test/test_imagetrim.cpp \
      test/test_pagecover.cpp \
      test/test_pagecrop.cpp \
      test/test_docfacts.cpp \
      test/test_activitylog.cpp \
      test/test_backgroundwork.cpp \
      test/test_pagefind.cpp \
      test/test_camera.cpp \
      test/test.cpp \
      test/suite.cpp \
      test/test_desktopui.cpp \
      test/test_dirmodel.cpp \
      test/test_dirview.cpp \
      test/test_file.cpp \
      test/test_ops.cpp \
      test/test_pageinfo.cpp \
      test/test_pagewidget.cpp \
      test/test_pscan.cpp \
      test/test_qscanner.cpp \
      test/test_searchserver.cpp \
      test/test_demoserver.cpp \
      test/test_ocrsearch.cpp \
      test/test_localbackend.cpp \
      test/test_clientconf.cpp \
      test/test_updatecheck.cpp \
      test/test_mail.cpp \
      test/test_secrets.cpp \
      test/test_crashreport.cpp \
      test/test_help.cpp \
      test/test_assistant.cpp \
      test/test_claudeapi.cpp \
      test/test_asker.cpp \
      test/test_mcp.cpp \
      test/test_sliderbox.cpp \
      test/test_scanstatus.cpp \
      test/test_xmlconfig.cpp \
      test/test_stackname.cpp \
      test/test_scanformat.cpp \
      test/test_async.cpp \
      test/test_traffic.cpp \
      test/remoteharness.cpp \
      test/test_fakescan.cpp \
      test/test_screenshots.cpp \
      test/test_video.cpp \
      test/test_viewer.cpp \
      viewerdoc.cpp \
      viewerpages.cpp \
      viewerwindow.cpp \
      searchserver.cpp \
      demoserver.cpp \
      frontserver.cpp \
      serverlog.cpp \
      tokenstore.cpp \
      reporeader.cpp \
      userstore.cpp

   HEADERS += test/suite.h \
      test/test_desktopui.h \
      test/test_dirmodel.h \
      test/test_dirview.h \
      test/test_file.h \
      test/test_ops.h \
      test/test_pageinfo.h \
      test/test_pagewidget.h \
      test/fakecontrol.h \
      test/test_pscan.h \
      test/test_qscanner.h \
      test/test_utils.h \
      test/test_imagetrim.h \
      test/test_pagecover.h \
      test/test_pagecrop.h \
      test/test_docfacts.h \
      test/test_activitylog.h \
      test/test_backgroundwork.h \
      test/test_pagefind.h \
      test/test_camera.h \
      test/test_searchserver.h \
      test/test_demoserver.h \
      test/test_ocrsearch.h \
      test/test_localbackend.h \
      test/test_clientconf.h \
      test/test_updatecheck.h \
      test/test_mail.h \
      test/test_secrets.h \
      test/fakegoogle.h \
      test/fakehttp.h \
      test/test_crashreport.h \
      test/test_help.h \
      test/test_assistant.h \
      test/test_claudeapi.h \
      test/fakeclaude.h \
      test/test_asker.h \
      test/test_mcp.h \
      test/test_sliderbox.h \
      test/test_scanstatus.h \
      test/test_xmlconfig.h \
      test/test_stackname.h \
      test/test_scanformat.h \
      test/test_async.h \
      test/test_traffic.h \
      test/remoteharness.h \
      test/test_fakescan.h \
      test/test_screenshots.h \
      test/test_video.h \
      test/test_viewer.h \
      viewerdoc.h \
      viewerpages.h \
      viewerwindow.h \
      test/fakescan/fakescan.h \
      test/scansettings.h \
      searchserver.h \
      demoserver.h \
      frontserver.h \
      serverlog.h \
      tokenstore.h \
      reporeader.h \
      userstore.h

    QMAKE_CXXFLAGS += -DENABLE_TEST
    QT += concurrent
    # a GUI-subsystem executable has no stdout on Windows, so the test
    # results would be lost
    win32: CONFIG += console
    # the tests and the scripts which make their files run ./paperman,
    # which on macOS would otherwise be inside paperman.app
    macx: CONFIG -= app_bundle
}

# tif_fax3sm.c   - causes tifflib to break

#CONFIG  += qt warn_on release static

#release


# Keep the generated files out of the source directory. This must apply on
# every platform: the server build shares the directory and would otherwise
# pick up these objects, compiled with widgets, instead of its own
UI_DIR = .ui
MOC_DIR = .moc
OBJECTS_DIR = .obj

macx {
    # the mail program is reached through AppKit's share services
    OBJECTIVE_SOURCES += mailer_mac.mm
    LIBS += -framework AppKit

    # Homebrew keeps its libraries under its own prefix, which qmake does
    # not search, and has no Poppler with the Qt bindings, which is built
    # separately; pkg-config finds them all
    CONFIG += link_pkgconfig
    PKGCONFIG += libpodofo poppler-qt6 sane-backends libtiff-4 libjpeg
    # a Poppler built with CMake is found through the search path, so
    # add the directory it is in
    QMAKE_RPATHDIR += $$system(pkg-config --variable=libdir poppler-qt6)

    # what macOS shows of the application: its icon, name and version,
    # which qmake puts in Info.plist. The version comes from config.h
    ICON = packaging/macos/paperman.icns
    QMAKE_TARGET_BUNDLE_PREFIX = io.github.sjg20
    CONFIG_H = $$cat($$PWD/config.h, lines)
    VERSION_LINE = $$find(CONFIG_H, CONFIG_version_str)
    VERSION = $$replace(VERSION_LINE, '.*"(.*)".*', \\1)
}

win32 {
    # MSYS2 lays the headers out under the toolchain prefix; qmake does not
    # know about them, so ask pkg-config for poppler and podofo
    CONFIG += link_pkgconfig
    PKGCONFIG += libpodofo
    equals(QT_MAJOR_VERSION, 6): PKGCONFIG += poppler-qt6
    equals(QT_MAJOR_VERSION, 5): PKGCONFIG += poppler-qt5
    # the tests run with the source directory as the working directory, so
    # keep the executable next to the sources rather than in debug/release
    CONFIG -= debug_and_release
    DESTDIR = .

    # clock_gettime() is in winpthreads, which GCC links anyway but the
    # Clang toolchain, as used for Windows on Arm, does not
    LIBS += -lpthread

    # what Windows shows of the program: its icon, in Explorer and on the
    # shortcuts and files the installer makes, and its details, under
    # Properties. qmake writes the resource file from these. The version
    # comes from config.h, so that it is kept in one place
    RC_ICONS = app/windows/runner/resources/app_icon.ico
    CONFIG_H = $$cat($$PWD/config.h, lines)
    VERSION_LINE = $$find(CONFIG_H, CONFIG_version_str)
    VERSION = $$replace(VERSION_LINE, '.*"(.*)".*', \\1)
    QMAKE_TARGET_PRODUCT = Paperman
    QMAKE_TARGET_DESCRIPTION = Paperman
    QMAKE_TARGET_COMPANY = Simon Glass
    QMAKE_TARGET_COPYRIGHT = Copyright (C) Simon Glass, GPL-2

    # 'make installer' builds the installer for what was just built, with
    # Paperman Viewer, which it carries too
    installer.commands = cd $$PWD && \
        $$QMAKE_QMAKE paperman-viewer.pro -o viewer.mk && \
        $(MAKE) -f viewer.mk && scripts/win-installer.sh
    installer.depends = $(DESTDIR_TARGET)
    QMAKE_EXTRA_TARGETS += installer
}

QT += xml

# custom target 'doc' in *.pro file
dox.target = doc
dox.commands = doxygen Doxyfile; \
    test -d doxydoc/html/images || mkdir doxydoc/html/images; \
    cp documentation/images/* doxydoc/html/images
dox.depends =

# a browser has no PDF libraries: see above
wasm {
    SOURCES -= filepdf.cpp pdfio.cpp
    HEADERS -= filepdf.h pdfio.h
}
