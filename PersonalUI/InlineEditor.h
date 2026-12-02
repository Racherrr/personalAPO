#pragma once
#include <QJsonObject>
#include <functional>
class QWidget;

namespace ui
{
void installEditorLabels();
QString nodeSummary(const QJsonObject& node);
QWidget* inlineEditor(const QJsonObject& node, const QString& configPath,
    std::function<void(const QJsonObject&)> changed);
QJsonObject newFilter(int type, double hz, double gain);
QWidget* inlineFilter(const QJsonObject& filter, std::function<void(const QJsonObject&)> changed);
QWidget* inlineVst(const QString& path, const QString& state, std::function<void(const QString&)> changed);
}
