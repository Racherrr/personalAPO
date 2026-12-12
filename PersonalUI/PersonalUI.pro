QT += widgets network
CONFIG += c++17
TEMPLATE = app
TARGET = PersonalApoUI
QMAKE_CXXFLAGS += /utf-8
INCLUDEPATH += $$PWD/..
LIBS += -luser32 -ldwmapi -ladvapi32 -lshell32
SOURCES += ../Core/Config/TrustedVst.cpp ../Core/Config/ConfigImport.cpp PersonalApoUiMain.cpp HelpButton.cpp InlineEditor.cpp ../Core/Config/ApoConfig.cpp Theme.cpp ResponsePlot.cpp ../filters/BiQuad.cpp ../helpers/GainIterator.cpp
HEADERS += ../Core/Config/TrustedVst.h ../Core/Config/ConfigImport.h HelpButton.h InlineEditor.h NodeHelp.h ../Core/Config/ApoConfig.h ../Core/Config/AtomicFile.h Theme.h ResponsePlot.h
SOURCES += ../Core/Presets/PresetStore.cpp ResponseCalculator.cpp MainWindow.cpp DevicesPage.cpp LiveApply.cpp NodeEditor.cpp NodeDetails.cpp Presets.cpp PresetCycle.cpp ../Core/Presets/CycleTransaction.cpp SettingsPage.cpp EditorLabels.cpp ../Core/Devices/ManagerClient.cpp ../Core/Settings/SettingsStore.cpp ../Core/Config/LiveConfigTransaction.cpp MigrationConfig.cpp MigrationTransaction.cpp MigrationPage.cpp
HEADERS += ../Core/Presets/CyclePlan.h ../Core/Presets/PresetStore.h ResponseCalculator.h MainWindow.h EditorWidgets.h EditorLabels.h ../Core/Devices/ManagerClient.h ../Core/Settings/SettingsStore.h ../Core/Config/LiveConfigTransaction.h LiveApplyState.h ../Core/Editing/NodeHistory.h
RESOURCES += theme.qrc defaults.qrc
RC_ICONS = $$PWD/../assets/icons/personalapo.ico
include(InlineEditor.pri)
win32 {
    DEFINES += _WIN32_WINNT=0x0A00 NOMINMAX
    SOURCES += $$INLINE_CONTROLS_DIR/guis/VSTPluginFilterGUI.cpp $$INLINE_CONTROLS_DIR/guis/VSTPluginFilterGUIDialog.cpp \
        ../helpers/VSTPluginLibrary.cpp ../helpers/VSTPluginInstance.cpp ../helpers/AbstractLibrary.cpp \
        ../helpers/RegistryHelper.cpp ../helpers/StringHelper.cpp ../helpers/LogHelper.cpp
    HEADERS += $$INLINE_CONTROLS_DIR/guis/VSTPluginFilterGUI.h $$INLINE_CONTROLS_DIR/guis/VSTPluginFilterGUIDialog.h
    FORMS += $$INLINE_CONTROLS_DIR/guis/VSTPluginFilterGUI.ui $$INLINE_CONTROLS_DIR/guis/VSTPluginFilterGUIDialog.ui
    LIBS += -ldbghelp -lole32 -lshlwapi -lauthz -lcrypt32 -lversion
}

SOURCES += ComparisonEntry.cpp ComparisonWindow.cpp ComparisonPanels.cpp ComparisonSession.cpp
HEADERS += ComparisonWindow.h ComparisonSession.h

SOURCES += OutputAnalysis.cpp
HEADERS += OutputAnalysis.h ComparisonControls.h IntegratedCaption.h GraphRange.h

SOURCES += AuditionJournal.cpp AuditionController.cpp
HEADERS += AuditionJournal.h AuditionController.h
