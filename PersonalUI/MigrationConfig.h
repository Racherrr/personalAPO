#pragma once

#include "Core/Devices/ManagerClient.h"
#include <QJsonObject>
#include <QByteArray>

namespace ui
{
struct MigrationConfig
{
    QString error;
    QJsonObject document;
    QByteArray aliases, config;
};

enum class MigrationFileState { original, switched, conflict };
MigrationFileState migrationFileState(const QByteArray& actual, const QByteArray& before, const QByteArray& after);
bool validMigration(const EndpointMigration& ticket);
MigrationConfig prepareMigration(const EndpointMigration& ticket, const QJsonObject& document,
    const QByteArray& aliases, const QString& configPath, const QByteArray& config);
}
