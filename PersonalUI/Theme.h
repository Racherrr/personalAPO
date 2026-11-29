#pragma once
#include <QIcon>

class QWidget;

namespace ui
{
enum class Glyph { speaker, mic, grip, expand, collapse, more };
QIcon glyph(Glyph symbol);
void setSystemFont();
void applyTheme(QWidget& window, bool dark);
}
