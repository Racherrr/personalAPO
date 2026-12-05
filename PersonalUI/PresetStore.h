#pragma once
#include <QJsonObject>
#include <QString>

namespace ui
{
struct PresetWrite
{
    QJsonObject preset;
    QString error;
};

QJsonObject readImportedPreset(const QString& path);
PresetWrite savePresetText(const QString& folder, const QString& name, QJsonObject preset, bool saveAs);
}
