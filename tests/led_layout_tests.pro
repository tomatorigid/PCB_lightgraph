QT += core gui testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = led_layout_tests

INCLUDEPATH += ..

SOURCES += \
    tst_led_layout.cpp \
    ../ledlayoutengine.cpp \
    ../boardshape.cpp

HEADERS += \
    ../ledlayoutengine.h \
    ../boardshape.h \
    ../ledstrip.h
