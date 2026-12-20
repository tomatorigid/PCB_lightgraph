QT += core gui testlib opengl
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = adaptive_halftone_tests

INCLUDEPATH += ..

SOURCES += \
    tst_adaptive_halftone.cpp \
    ../imageprocessor.cpp \
    ../speckfilter.cpp \
    ../gpurenderbackend.cpp \
    ../regionmodel.cpp

HEADERS += \
    ../imageprocessor.h \
    ../speckfilter.h \
    ../gpurenderbackend.h \
    ../regionmodel.h \
    ../ledstrip.h
