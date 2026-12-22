QT += core gui svg testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = led_composite_mask_tests

INCLUDEPATH += ..

SOURCES += \
    tst_led_composite_mask.cpp \
    ../ledlayoutengine.cpp \
    ../boardshape.cpp

HEADERS += \
    ../ledlayoutengine.h \
    ../boardshape.h \
    ../ledstrip.h
