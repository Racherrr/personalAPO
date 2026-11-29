QT += widgets network
CONFIG += c++17
TEMPLATE = app
TARGET = PersonalApoUI
QMAKE_CXXFLAGS += /utf-8 /FIcfloat
INCLUDEPATH += $$PWD/..
LIBS += -luser32 -ldwmapi -ladvapi32 -lshell32
SOURCES += main.cpp HelpButton.cpp InlineEditor.cpp Programs.cpp ApoConfig.cpp Theme.cpp ResponsePlot.cpp ../filters/BiQuad.cpp ../helpers/GainIterator.cpp
HEADERS += HelpButton.h InlineEditor.h NodeHelp.h Programs.h ApoConfig.h Theme.h ResponsePlot.h
RESOURCES += theme.qrc
RC_ICONS = $$PWD/../assets/icons/personalapo.ico
include(InlineEditor.pri)
