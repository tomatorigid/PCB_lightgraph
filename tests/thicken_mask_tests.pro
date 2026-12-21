QT += core gui testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = thicken_mask_tests

INCLUDEPATH += ..

SOURCES += \
    tst_thicken_mask.cpp \
    ../edgesharpener.cpp \
    ../gaussian_blur.cpp \
    ../dp_simplify.cpp

HEADERS += \
    ../edgesharpener.h \
    ../gaussian_blur.h \
    ../dp_simplify.h
