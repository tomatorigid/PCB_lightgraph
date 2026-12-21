QT += core gui testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = thin_wire_tests

INCLUDEPATH += ..

SOURCES += \
    tst_thin_wire.cpp \
    ../edgesmoother.cpp

HEADERS += \
    ../edgesmoother.h
