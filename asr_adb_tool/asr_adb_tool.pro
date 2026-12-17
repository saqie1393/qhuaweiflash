QT       += core gui widgets network
CONFIG   += c++11
TARGET    = asr_adb_tool
TEMPLATE  = app

# GUI app: no console window on Windows
CONFIG   -= console

SOURCES  += main.cpp \
            mainwindow.cpp \
            wwmd5.c

HEADERS  += mainwindow.h \
            wwmd5.h
