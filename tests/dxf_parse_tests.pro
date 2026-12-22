QT += core gui svg testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = dxf_parse_tests

INCLUDEPATH += ..

SOURCES += \
    tst_dxf_parse.cpp \
    ../boardshape.cpp

HEADERS += \
    ../boardshape.h
