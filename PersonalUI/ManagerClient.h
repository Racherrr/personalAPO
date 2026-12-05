#pragma once
#include "Manager/UiMessage.h"
#include <QString>
#include <QVector>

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

struct ManagerSnapshot
{
    QVector<Endpoint> devices;
    QString status;
    bool ready{};
    bool registrationReady{};
    bool deviceReadIncomplete{};
};

manager::UiReply requestManager(manager::UiRequest request);
ManagerSnapshot readManager(const QString& path);
// Returns the GUID only for the same active, uniquely identified APO endpoint.
QString availableEndpoint(const ManagerSnapshot& snapshot, const QString& id, bool enabled);
}
