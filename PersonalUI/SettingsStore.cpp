#include "SettingsStore.h"
#include <QFile>
#include <QSaveFile>

using namespace Qt::StringLiterals;

namespace ui
{
QString dataDirectory()
{
    return qEnvironmentVariable("LOCALAPPDATA") + "/personalAPO";
}

bool writeJson(const QString& path, const QJsonObject& data)
{
    QSaveFile file(path);
    const auto bytes = QJsonDocument(data).toJson();
    return bytes.size() <= 16 * 1024 * 1024 && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QJsonDocument readJson(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) return {};
    return QJsonDocument::fromJson(file.readAll());
}

QJsonObject ProgramSettings::registered() const
{
    auto programs = document_.value("programs").toObject();
    const auto devices = document_.value("devices").toObject();
    for (const auto& device : devices)
    {
        const auto apps = device.toObject().value("apps").toObject();
        for (const auto& id : apps.keys())
            if (!programs.contains(id)) programs[id] = QJsonObject{{"path", id}};
    }
    return programs;
}

void ProgramSettings::setRegistered(const QJsonObject& programs)
{
    document_["programs"] = programs;
}

QStringList ProgramSettings::presetNames() const
{
    return document_.value("presets").toObject().keys();
}

QString ProgramSettings::mapping(const QString& deviceKey, const QString& programId) const
{
    return document_.value("devices").toObject().value(deviceKey).toObject()
        .value("apps").toObject().value(programId).toString();
}

void ProgramSettings::setMapping(const QString& deviceKey, const QString& programId, const QString& preset)
{
    auto devices = document_.value("devices").toObject();
    auto device = devices.value(deviceKey).toObject();
    auto apps = device.value("apps").toObject();
    apps[programId] = preset;
    device["apps"] = apps;
    devices[deviceKey] = device;
    document_["devices"] = devices;
}

void ProgramSettings::moveMappings(const QString& from, const QString& to)
{
    auto devices = document_.value("devices").toObject();
    for (const auto& key : devices.keys())
    {
        auto device = devices.value(key).toObject();
        auto apps = device.value("apps").toObject();
        if (!apps.contains(from)) continue;
        const auto preset = apps.take(from);
        if (!to.isEmpty()) apps[to] = preset;
        device["apps"] = apps;
        devices[key] = device;
    }
    document_["devices"] = devices;
}

}
