QT += core gui widgets network

CONFIG += c++17
CONFIG -= app_bundle

TEMPLATE = app
TARGET = ChatClient

SOURCES += \
    ClientWindow.cpp \
    main.cpp

HEADERS += \
    ClientWindow.h

FORMS += \
    ClientWindow.ui
