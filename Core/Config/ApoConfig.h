#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QString>
#include <QStringList>
#include <QSet>
#include <QHash>

namespace ui
{
struct ConfigResult
{
    QString error;
    QByteArray bytes;
};

struct ManagedBlock
{
    qsizetype start{}, end{};
    QByteArray commands;
};
struct ManagedConfig
{
    QString error;
    bool managed{};
    QHash<QString, ManagedBlock> blocks;
};
ManagedConfig inspectManagedConfig(const QByteArray& bytes);

const QStringList& standardChannels();
QString installedConfigPath();
QString installedSelectorPath();
QString installedDevSelectorPath();
ConfigResult readConfig(const QString& path);
QByteArray configHash(const QByteArray& bytes);
ConfigResult prepareConfig(const QByteArray& current, const QByteArray& expectedHash,
    const QString& guid, const QJsonArray& nodes, bool enabled);
QString replaceConfig(const QString& path, const QString& backupDirectory,
    const QByteArray& current, const QByteArray& next, bool checkpoint = true, const QByteArray& originalHash = {},
    const QByteArray* checkpointContents = nullptr);
QString cleanConfigBackups(const QString& directory, const QByteArray& originalHash);
}
