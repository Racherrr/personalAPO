#pragma once
#include <QJsonObject>
#include <functional>
class QWidget;

namespace ui
{
QString nodeSummary(const QJsonObject& node);
QWidget* inlineEditor(const QJsonObject& node, const QString& configPath,
    std::function<void(const QJsonObject&)> changed);
QWidget* inlineFilter(const QJsonObject& filter, std::function<void(const QJsonObject&)> changed);
}
