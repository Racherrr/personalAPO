#pragma once

#include <QString>
#include <QStringList>
#include <QList>
#include <cstring>
#include <windows.h>
#include <DeviceAPOInfo.h>

class QWidget;

namespace activation
{
struct EndpointChange
{
    QString guid;
    QString name;
    bool capture{};
    bool installed{};
    DeviceAPOInfo::InstallState settings;
    QString recoveryNote{};
};

bool confirmRegistration(QWidget* parent, qsizetype count, bool verifyOnly = false);
bool activeEndpoint(const QString& guid, bool capture);
bool sameSettings(const DeviceAPOInfo::InstallState& left, const DeviceAPOInfo::InstallState& right);
bool changeRegistration(DeviceAPOInfo& before, EndpointChange& endpoint);

// Executes after registration verification while the scoped lifecycle mutex is held.
// Returns the registration result independently from service reinitialization.
int finishRegistration(QWidget* parent, const QList<EndpointChange>& changes,
    int unchanged, const QStringList& failures, const QStringList& notes);
}
