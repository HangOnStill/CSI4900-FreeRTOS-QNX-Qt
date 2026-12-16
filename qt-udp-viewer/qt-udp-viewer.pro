QT += widgets network

CONFIG += c++17
TEMPLATE = app
TARGET = qt-udp-viewer

INCLUDEPATH += ../macintosh-r2/include
SOURCES += main.cpp ../macintosh-r2/src/trace_metrics_v2.c
HEADERS += ../macintosh-r2/include/trace_metrics_v2.h
