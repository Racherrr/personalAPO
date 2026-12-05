#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

namespace ui
{
QString dataDirectory();
bool writeJson(const QString& path, const QJsonObject& data);
QJsonDocument readJson(const QString& path);
// Narrow view used by Programs. Only program records and per-device mappings are writable.
class ProgramSettings
{
public:
    explicit ProgramSettings(QJsonObject& document) : document_(document) {}
    QJsonObject registered() const;
    void setRegistered(const QJsonObject& programs);
    QStringList presetNames() const;
    QString mapping(const QString& deviceKey, const QString& programId) const;
    void setMapping(const QString& deviceKey, const QString& programId, const QString& preset);
    void moveMappings(const QString& from, const QString& to);

private:
    QJsonObject& document_;
};
}
