#pragma once
#include "ApoConfig.h"
#include <QJsonArray>
#include <QJsonObject>
namespace ui
{
bool migrateLegacyVst(QJsonObject& document);
QJsonArray importNodes(const QByteArray& bytes);
QJsonArray importFile(const QString& path);
QJsonObject builtinPresets();
ConfigResult exportPresetText(const QJsonObject& preset, const QString& destination);
}
