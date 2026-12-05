#pragma once
#include <QHash>
#include <QSet>
#include <QTimer>
#include <optional>

namespace ui
{
// GUI-thread state. The worker receives only immutable transaction inputs.
struct LiveApplyState
{
    QTimer applyTimer, backupIdle;
    unsigned backupGeneration{};
    std::optional<unsigned> backedGeneration;
    QHash<QString, QPair<bool, bool>> pendingApplies;
    bool applyInFlight{}, closeAfterApply{};
    QString writingDevice;
    bool writingEnabled{};
    QHash<QString, QString> liveErrors;
    QSet<QString> startupReconciled;
};
}
