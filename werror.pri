# CONFIG+=werror makes each warning from the compiler an error, as the
# CI builds do, so that a new warning is fixed rather than left
werror {
    QMAKE_CFLAGS += -Werror
    QMAKE_CXXFLAGS += -Werror
}
