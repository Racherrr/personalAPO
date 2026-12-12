#pragma once
#include <QByteArray>
#include <QJsonArray>
#include <QString>

namespace ui
{
struct ConfigWrite
{
    QString path, backup, id, guid, snapshotPath;
    QByteArray expected, originalHash;
    QJsonArray nodes;
    bool enabled, checkpoint, first;
    bool requireDefaultOutput{};
};

struct WriteResult
{
    QString error;
    QByteArray before, after;
};

// Runs on a worker with a value snapshot. The caller serializes writes and commits editor metadata.
WriteResult writeConfig(const ConfigWrite& request);
}
