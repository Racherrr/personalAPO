#pragma once
#include <QIcon>
#include <QCheckBox>
#include <QVariantAnimation>

class QWidget;

namespace ui
{
class KeyboardCheckBox final : public QCheckBox
{
public:
    using QCheckBox::QCheckBox;
protected:
    void focusInEvent(QFocusEvent*) override;
    void paintEvent(QPaintEvent*) override;
private:
    bool keyboardFocus_{};
};

class ToggleSwitch final : public QCheckBox
{
public:
    explicit ToggleSwitch(const QString& text = {}, QWidget* parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }
protected:
    bool hitButton(const QPoint& point) const override;
    void paintEvent(QPaintEvent*) override;
private:
    QVariantAnimation animation_;
    qreal position_{};
};

enum class Glyph { speaker, mic, grip, expand, collapse, more, add, edit, copy, remove, folder, refresh, exportFile, save, up, down, settings, devices, power, minimize, maximize, restore, close, undo, redo, duplicate, studio, analysis, cycle, keyboard };
QIcon glyph(Glyph symbol);
QSize glyphSize(Glyph symbol, const QFont& font);
void installStyle();
void setSystemFont();
QPalette editorPalette(bool dark);
void applyTheme(QWidget& window, bool dark);
}
