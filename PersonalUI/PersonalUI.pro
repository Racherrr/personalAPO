QT += widgets network
CONFIG += c++17
TEMPLATE = app
TARGET = PersonalApoUI
QMAKE_CXXFLAGS += /utf-8 /FIcfloat
INCLUDEPATH += $$PWD/..
LIBS += -luser32 -ldwmapi -ladvapi32 -lshell32
SOURCES += TrustedVst.cpp ConfigImport.cpp PersonalApoUiMain.cpp HelpButton.cpp InlineEditor.cpp Programs.cpp ApoConfig.cpp Theme.cpp ResponsePlot.cpp ../filters/BiQuad.cpp ../helpers/GainIterator.cpp
HEADERS += TrustedVst.h ConfigImport.h HelpButton.h InlineEditor.h NodeHelp.h Programs.h ApoConfig.h Theme.h ResponsePlot.h
RESOURCES += theme.qrc defaults.qrc
RC_ICONS = $$PWD/../assets/icons/personalapo.ico
include(InlineEditor.pri)
win32 {
    DEFINES += _WIN32_WINNT=0x0A00 NOMINMAX
    SOURCES += ../Editor/guis/VSTPluginFilterGUI.cpp ../Editor/guis/VSTPluginFilterGUIDialog.cpp \
        ../helpers/VSTPluginLibrary.cpp ../helpers/VSTPluginInstance.cpp ../helpers/AbstractLibrary.cpp \
        ../helpers/RegistryHelper.cpp ../helpers/StringHelper.cpp ../helpers/LogHelper.cpp
    HEADERS += ../Editor/guis/VSTPluginFilterGUI.h ../Editor/guis/VSTPluginFilterGUIDialog.h
    FORMS += ../Editor/guis/VSTPluginFilterGUI.ui ../Editor/guis/VSTPluginFilterGUIDialog.ui
    LIBS += -ldbghelp -lole32 -lshlwapi -lauthz -lcrypt32 -lversion
}
