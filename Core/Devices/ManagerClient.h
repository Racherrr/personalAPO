#pragma once
#include "Manager/UiMessage.h"
#include <QString>
#include <QVector>
#include <optional>

namespace ui
{
struct Endpoint
{
    QString key, name, slot;
    bool isDefault{}, target{};
    QString guid{};
    bool operator==(const Endpoint& other) const
    {
        return key == other.key && name == other.name && slot == other.slot && guid == other.guid &&
            isDefault == other.isDefault && target == other.target;
    }
};

struct EndpointMigration
{
    QString token, logicalId, oldKey, oldGuid, newKey, newGuid, name;
};
struct ManagerSnapshot
{
    QVector<Endpoint> devices;
    QString status;
    EndpointMigration migration;
    bool ready{};
    bool registrationReady{};
    bool deviceReadIncomplete{};
};

manager::UiReply requestManager(manager::UiRequest request);
unsigned readCycleShortcut();
manager::UiReply setCycleShortcut(unsigned value);
std::optional<manager::MigrationReply> requestMigration(QChar action, const QString& token, quintptr sender);
ManagerSnapshot readManager(const QString& path);
QString playingOutput(const ManagerSnapshot& snapshot);
bool defaultOutputMatches(const QString& key);
// Returns the GUID only for the same active, uniquely identified APO endpoint.
QString availableEndpoint(const ManagerSnapshot& snapshot, const QString& id, bool enabled);
}
