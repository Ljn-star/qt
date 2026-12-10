QT += core gui widgets network

CONFIG += c++17
CONFIG -= app_bundle

TEMPLATE = app
TARGET = ChatServer

SOURCES += \
    main.cpp \
    ServerWindow.cpp \
    ServerWorker.cpp

HEADERS += \
    ServerWindow.h \
    ServerWorker.h

FORMS += \
    ServerWindow.ui
