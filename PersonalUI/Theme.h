#pragma once
#include <QIcon>
#include <QCheckBox>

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

enum class Glyph { speaker, mic, grip, expand, collapse, more };
QIcon glyph(Glyph symbol);
void setSystemFont();
void applyTheme(QWidget& window, bool dark);
}
