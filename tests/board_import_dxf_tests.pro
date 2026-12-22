QT += core gui widgets svg testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = board_import_dxf_tests

INCLUDEPATH += ..

SOURCES += \
    tst_board_import_dxf.cpp \
    ../boardimportdialog.cpp \
    ../boardshape.cpp

HEADERS += \
    ../boardimportdialog.h \
    ../boardshape.h \
    ../applang.h
