#pragma once

#include "Core/Config/LiveConfigTransaction.h"
#include <QJsonObject>

namespace ui
{
struct AuditionEdit
{
    QJsonArray nodes;
    double gain{};
    bool enabled{};
    bool operator==(const AuditionEdit& other) const
    { return nodes == other.nodes && gain == other.gain && enabled == other.enabled; }
};

struct AuditionCommit
{
    WriteResult write;
    QString token;
};

// Owns one verified configuration scope. Calls must be serialized by the owner.
class AuditionJournal
{
public:
    QString begin(const QString& record, ConfigWrite scope, bool powered);
    QString audition(const AuditionEdit& edit);
    AuditionCommit stageCommit(const QJsonArray& nodes);
    QString confirmCommit();
    QString restore(const QJsonObject& committed = {});
    static QString recover(const QString& record, const QString& installedPath, const QString& backup,
        const QJsonObject& document);
    static bool exists(const QString& record);

private:
    WriteResult transition(const AuditionEdit& edit, const QString& commit);
    bool saveState(const QByteArray& pending, const QString& commit) const;

    ConfigWrite scope_;
    QString record_, session_;
    QByteArray original_, revision_, staged_;
    bool powered_{};
};
}
