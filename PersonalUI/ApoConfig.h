#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QString>
#include <QStringList>

namespace ui
{
struct ConfigResult
{
    QString error;
    QByteArray bytes;
};

const QStringList& standardChannels();
QString installedConfigPath();
QString installedSelectorPath();
QString installedDevSelectorPath();
ConfigResult readConfig(const QString& path);
QByteArray configHash(const QByteArray& bytes);
ConfigResult prepareConfig(const QByteArray& current, const QByteArray& expectedHash,
    const QString& guid, const QJsonArray& nodes, bool enabled);
QString replaceConfig(const QString& path, const QString& backupDirectory,
    const QByteArray& current, const QByteArray& next);
}
