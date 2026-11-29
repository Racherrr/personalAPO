DEFINES += PERSONAL_APO_INLINE_EDITOR
EDITOR_DIR = $$clean_path($$PWD/../Editor)
INCLUDEPATH += $$EDITOR_DIR $$EDITOR_DIR/guis $$EDITOR_DIR/widgets
sources = IFilterGUI helpers/GUIHelper guis/PreampFilterGUI guis/DelayFilterGUI guis/BiQuadFilterGUI \
    guis/GraphicEQFilterGUI guis/GraphicEQFilterGUIItem guis/GraphicEQFilterGUIScene guis/GraphicEQFilterGUIView \
    widgets/FrequencyPlotItem widgets/FrequencyPlotScene widgets/FrequencyPlotView \
    widgets/FrequencyPlotHRuler widgets/FrequencyPlotVRuler
win32: sources += widgets/ResizingLineEdit widgets/EscapableLineEdit
for(source, sources) {
    SOURCES += $$EDITOR_DIR/$${source}.cpp
    HEADERS += $$EDITOR_DIR/$${source}.h
}
FORMS += $$EDITOR_DIR/guis/PreampFilterGUI.ui $$EDITOR_DIR/guis/DelayFilterGUI.ui $$EDITOR_DIR/guis/BiQuadFilterGUI.ui $$EDITOR_DIR/guis/GraphicEQFilterGUI.ui
RESOURCES += $$PWD/inline-editor.qrc
