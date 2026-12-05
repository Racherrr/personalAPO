#pragma once
#include <QStringList>

class QLabel;

namespace ui
{
extern const QStringList kinds;
QLabel* heading(const QString& text);
QString clipName(const QString& name);
}
