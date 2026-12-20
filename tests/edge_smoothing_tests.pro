QT += core gui testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = edge_smoothing_tests

INCLUDEPATH += ..

SOURCES += \
    tst_edge_smoothing.cpp \
    ../edgesmoother.cpp

HEADERS += \
    ../edgesmoother.h
