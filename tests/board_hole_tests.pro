QT += core gui svg testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = board_hole_tests

INCLUDEPATH += ..

SOURCES += \
    tst_board_hole.cpp \
    ../boardshape.cpp

HEADERS += \
    ../boardshape.h
