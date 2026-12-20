QT += core gui testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = layer_export_tests

INCLUDEPATH += ..

SOURCES += \
    tst_layer_export.cpp \
    ../layergenerator.cpp \
    ../boardshape.cpp

HEADERS += \
    ../layergenerator.h \
    ../boardshape.h \
    ../ledstrip.h
