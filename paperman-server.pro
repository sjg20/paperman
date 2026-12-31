TEMPLATE = app
TARGET = paperman-server
LANGUAGE = C++
QT += network
QT += gui
QT += concurrent
QT += sql

CONFIG += qt warn_on console
include(werror.pri)
CONFIG -= app_bundle

# No widgets module — Qt GUI only (for QImage, etc.)
DEFINES += QT_NO_WIDGETS

# Build date is written to builddate.h by GNUmakefile

equals(QT_MAJOR_VERSION, 6) {
  QT += core
  LIBS += -lpoppler-qt6
  INCLUDEPATH += /usr/include/poppler/qt6
}
equals(QT_MAJOR_VERSION, 5) {
  QT += core
  LIBS += -lpoppler-qt5
  INCLUDEPATH += /usr/include/poppler/qt5
}

LIBS += -lpodofo -ltiff -ljpeg -lz

# a customer's papers kept encrypted (--vault): Linux only, as it needs
# FUSE, and libsodium for the keys
linux {
    DEFINES += HAVE_VAULT
    CONFIG += link_pkgconfig
    PKGCONFIG += libsodium
    SOURCES += keywrap.cpp vault.cpp vaultserver.cpp
    HEADERS += keywrap.h vault.h vaultserver.h
}
INCLUDEPATH += /usr/include/podofo

HEADERS += builddate.h \
    imagetrim.h \
    backend.h \
    cachedfile.h \
    localbackend.h \
    desklayout.h \
    searchserver.h \
    demoserver.h \
    frontserver.h \
    serverlog.h \
    tokenstore.h \
    reporeader.h \
    stackedit.h \
    repoindex.h \
    searchindex.h \
    userstore.h \
    file.h \
    filemax.h \
    iostats.h \
    filejpeg.h \
    filepdf.h \
    fileother.h \
    utils.h \
    op.h \
    pdfio.h \
    err.h \
    mem.h \
    epeglite.h \
    ocr.h \
    ocrtess.h \
    ocrpage.h \
    pagecover.h \
    pagecrop.h \
    docfacts.h \
    askfiles.h \
    asktools.h \
    activitylog.h \
    backgroundwork.h \
    zip.h \
    zip_p.h \
    zipentry_p.h \
    config.h

SOURCES += searchserver.cpp \
    demoserver.cpp \
    frontserver.cpp \
    backend.cpp \
    desklayout.cpp \
    localbackend.cpp \
    serverlog.cpp \
    tokenstore.cpp \
    reporeader.cpp \
    stackedit.cpp \
    repoindex.cpp \
    searchindex.cpp \
    userstore.cpp \
    paperman-server.cpp \
    file.cpp \
    filemax.cpp \
    imagetrim.cpp \
    iostats.cpp \
    filejpeg.cpp \
    filepdf.cpp \
    fileother.cpp \
    utils.cpp \
    op.cpp \
    pdfio.cpp \
    err.cpp \
    mem.cpp \
    epeglite.cpp \
    ocr.cpp \
    ocrtess.cpp \
    ocrpage.cpp \
    pagecover.cpp \
    pagecrop.cpp \
    docfacts.cpp \
    askfiles.cpp \
    asktools.cpp \
    activitylog.cpp \
    backgroundwork.cpp \
    zip.cpp

unix {
    target.path = usr/bin
    target.files = paperman-server
    INSTALLS += target
}

win32 {
    CONFIG += link_pkgconfig
    PKGCONFIG += libpodofo
    equals(QT_MAJOR_VERSION, 6): PKGCONFIG += poppler-qt6
    equals(QT_MAJOR_VERSION, 5): PKGCONFIG += poppler-qt5
    CONFIG -= debug_and_release
    DESTDIR = .
}

message("Building Paperman Search Server")
message("Run 'qmake && make' to build")
