#pragma once
#include <QJsonArray>
#include <QJsonObject>
namespace ui
{
QJsonArray importNodes(const QByteArray& bytes);
QJsonArray importFile(const QString& path);
QJsonObject builtinPresets();
QJsonArray requirePluginReview(QJsonArray nodes);
}
