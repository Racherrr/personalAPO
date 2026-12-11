# Enables the editor-only API in the shared VST helpers.
win32: DEFINES += PERSONAL_APO_INLINE_EDITOR
INLINE_CONTROLS_DIR = $$clean_path($$PWD/Components/InlineControls)
INCLUDEPATH += $$INLINE_CONTROLS_DIR $$INLINE_CONTROLS_DIR/guis $$INLINE_CONTROLS_DIR/widgets
sources = IFilterGUI helpers/GUIHelper guis/PreampFilterGUI guis/DelayFilterGUI guis/BiQuadFilterGUI \
    guis/GraphicEQFilterGUI guis/GraphicEQFilterGUIItem guis/GraphicEQFilterGUIScene guis/GraphicEQFilterGUIView \
    widgets/FrequencyPlotItem widgets/FrequencyPlotScene widgets/FrequencyPlotView \
    widgets/FrequencyPlotHRuler widgets/FrequencyPlotVRuler
win32: sources += widgets/ResizingLineEdit widgets/EscapableLineEdit
for(source, sources) {
    SOURCES += $$INLINE_CONTROLS_DIR/$${source}.cpp
    HEADERS += $$INLINE_CONTROLS_DIR/$${source}.h
}
FORMS += $$INLINE_CONTROLS_DIR/guis/PreampFilterGUI.ui $$INLINE_CONTROLS_DIR/guis/DelayFilterGUI.ui $$INLINE_CONTROLS_DIR/guis/BiQuadFilterGUI.ui $$INLINE_CONTROLS_DIR/guis/GraphicEQFilterGUI.ui
RESOURCES += $$PWD/inline-editor.qrc
