#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QString>

namespace ui
{
struct ConfigResult
{
    QString error;
    QByteArray bytes;
};

QString installedConfigPath();
QString installedSelectorPath();
ConfigResult readConfig(const QString& path);
QByteArray configHash(const QByteArray& bytes);
ConfigResult prepareConfig(const QByteArray& current, const QByteArray& expectedHash,
    const QString& guid, const QJsonArray& nodes, bool enabled);
QString replaceConfig(const QString& path, const QString& backupDirectory,
    const QByteArray& current, const QByteArray& next);
}
