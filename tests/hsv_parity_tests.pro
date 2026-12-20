QT += core gui testlib
CONFIG += console testcase c++17
TEMPLATE = app
TARGET = hsv_parity_tests

INCLUDEPATH += ..

SOURCES += \
    tst_hsv_parity.cpp
