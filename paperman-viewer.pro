# Paperman Viewer: shows the pages of a stack, a PDF or an image, without
# the rest of Paperman
#
# Build with: qmake paperman-viewer.pro -o Makefile.viewer && make -f
# Makefile.viewer (or 'make paperman-viewer', through GNUmakefile)

TEMPLATE = app
TARGET = paperman-viewer
LANGUAGE = C++
QT += widgets printsupport svg concurrent network

CONFIG += qt warn_on
include(werror.pri)
CONFIG -= app_bundle

# The files are read with the same code as the desktop's, which leaves out
# its parts which reach into Paperman's main window when QT_NO_WIDGETS is
# set. The viewer's own windows use Qt Widgets as any program does
DEFINES += QT_NO_WIDGETS

# kept apart from the objects of paperman itself, which are built with
# Paperman's main window
MOC_DIR = .moc-viewer
OBJECTS_DIR = .obj-viewer
RCC_DIR = .rcc-viewer

equals(QT_MAJOR_VERSION, 6) {
  LIBS += -lpoppler-qt6
  INCLUDEPATH += /usr/include/poppler/qt6
}
equals(QT_MAJOR_VERSION, 5) {
  LIBS += -lpoppler-qt5
  INCLUDEPATH += /usr/include/poppler/qt5
}

LIBS += -lpodofo -ltiff -ljpeg -lz
INCLUDEPATH += /usr/include/podofo

HEADERS += viewerdoc.h \
    viewerpages.h \
    viewerwindow.h \
    svgicon.h \
    backgroundwork.h \
    config.h \
    crashdialog.h \
    crashreport.h \
    crashsend.h \
 help.h \
    epeglite.h \
    err.h \
    file.h \
    filejpeg.h \
    filemax.h \
    fileother.h \
    filepdf.h \
    imagetrim.h \
    iostats.h \
    mem.h \
    ocrpage.h \
    op.h \
    pagecover.h \
    pagecrop.h \
    pdfio.h \
    utils.h \
    zip.h \
    zip_p.h \
    zipentry_p.h

SOURCES += paperman-viewer.cpp \
    crashdialog.cpp \
    crashreport.cpp \
    crashsend.cpp \
 help.cpp \
    viewerdoc.cpp \
    viewerpages.cpp \
    viewerwindow.cpp \
    svgicon.cpp \
    backgroundwork.cpp \
    epeglite.cpp \
    err.cpp \
    file.cpp \
    filejpeg.cpp \
    filemax.cpp \
    fileother.cpp \
    filepdf.cpp \
    imagetrim.cpp \
    iostats.cpp \
    mem.cpp \
    ocrpage.cpp \
    op.cpp \
    pagecover.cpp \
    pagecrop.cpp \
    pdfio.cpp \
    utils.cpp \
    zip.cpp

RESOURCES += maxview.qrc

unix {
    target.path = usr/bin
    target.files = paperman-viewer
    INSTALLS += target
}

win32 {
    CONFIG += link_pkgconfig
    PKGCONFIG += libpodofo
    equals(QT_MAJOR_VERSION, 6): PKGCONFIG += poppler-qt6
    equals(QT_MAJOR_VERSION, 5): PKGCONFIG += poppler-qt5
    CONFIG -= debug_and_release
    DESTDIR = .

    # clock_gettime() is in winpthreads, which GCC links anyway but the
    # Clang toolchain, as used for Windows on Arm, does not
    LIBS += -lpthread

    # what Windows shows of the program, as for paperman: its icon and its
    # details, which code signing checks. The version comes from config.h
    RC_ICONS = app/windows/runner/resources/app_icon.ico
    CONFIG_H = $$cat($$PWD/config.h, lines)
    VERSION_LINE = $$find(CONFIG_H, CONFIG_version_str)
    VERSION = $$replace(VERSION_LINE, '.*"(.*)".*', \\1)
    QMAKE_TARGET_PRODUCT = Paperman
    QMAKE_TARGET_DESCRIPTION = Paperman Viewer
    QMAKE_TARGET_COMPANY = Simon Glass
    QMAKE_TARGET_COPYRIGHT = Copyright (C) Simon Glass, GPL-2
}

macx {
    # an application bundle, which macOS sends the files to open, as when
    # one is opened in the Finder
    CONFIG += app_bundle

    # Homebrew keeps its libraries under its own prefix, and Poppler with
    # the Qt bindings is built separately: pkg-config finds them, as for
    # paperman
    CONFIG += link_pkgconfig
    PKGCONFIG += libpodofo poppler-qt6 libtiff-4 libjpeg
    QMAKE_RPATHDIR += $$system(pkg-config --variable=libdir poppler-qt6)

    # its icon, name and version, and the files it opens, a stack among
    # them, whose type it declares
    ICON = packaging/macos/paperman.icns
    QMAKE_TARGET_BUNDLE_PREFIX = io.github.sjg20
    QMAKE_INFO_PLIST = packaging/macos/viewer-Info.plist
    CONFIG_H = $$cat($$PWD/config.h, lines)
    VERSION_LINE = $$find(CONFIG_H, CONFIG_version_str)
    VERSION = $$replace(VERSION_LINE, '.*"(.*)".*', \\1)
}
