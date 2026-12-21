QT += core gui testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = eprj3_geometry_tests

INCLUDEPATH += ..

SOURCES += \
    tst_eprj3_geometry.cpp \
    ../eprj3exporter.cpp \
    ../boardshape.cpp

HEADERS += \
    ../eprj3exporter.h \
    ../boardshape.h \
    ../ledstrip.h
