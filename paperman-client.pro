TEMPLATE = app
TARGET = paperman-client
LANGUAGE = C++
QT = core network concurrent

CONFIG += qt warn_on console
include(werror.pri)
CONFIG -= app_bundle

DEFINES += QT_NO_WIDGETS

HEADERS += backend.h \
    blockwatch.h \
    clientconf.h \
    backendstats.h \
    remotebackend.h

SOURCES += paperman-client.cpp \
    backend.cpp \
    blockwatch.cpp \
    clientconf.cpp \
    backendstats.cpp \
    remotebackend.cpp

unix {
    target.path = usr/bin
    target.files = paperman-client
    INSTALLS += target
}

message("Building Paperman client CLI")
