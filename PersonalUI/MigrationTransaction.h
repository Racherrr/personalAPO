#pragma once

#include "MigrationConfig.h"
#include <array>

namespace ui
{
enum class MigrationOutcome { committed, refused, pending };
struct MigrationResult
{
    MigrationOutcome outcome;
    QString message;
};
struct MigrationPreview
{
    QString error;
    std::array<QByteArray, 3> hashes;
};
MigrationPreview previewMigration(const QString& directory, const EndpointMigration& ticket, const QJsonObject& current);
bool hasMigrationJournal(const QString& directory);
MigrationResult runMigration(const QString& directory, const EndpointMigration& ticket,
    const QJsonObject& current, const MigrationPreview& preview, quintptr editor);
MigrationResult reconcileMigration(const QString& directory, quintptr editor);
}
