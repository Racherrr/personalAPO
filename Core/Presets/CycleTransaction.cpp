#include "CyclePlan.h"
#include "Core/Config/ApoConfig.h"
#include "Core/Config/LiveConfigTransaction.h"
#include "Core/Settings/SettingsStore.h"
#include "Manager/DevLifecycleLock.h"
#include <QFileInfo>

using namespace Qt::StringLiterals;

namespace ui
{
QString commitCycle(CyclePlan& plan, const QJsonObject& previous, const QString& documentPath,
    const QString& snapshotPath)
{
    // Keep the lifecycle mutex through metadata commit and possible rollback.
    manager::DevLifecycleLock operation;
    if (!operation) return u"장치 등록 또는 복구 중입니다."_s;
    const auto path = installedConfigPath();
    auto live = plan.document.value("liveConfig").toObject();
    const auto hash = live.value("hash").toString().toLatin1();
    const auto id = plan.output.key;
    const auto prior = previous.value("liveConfig");
    const bool first = prior.isUndefined() || (prior.isObject() && prior.toObject().isEmpty());
    if (!plan.error.isEmpty() || !id.startsWith("O:") || path.isEmpty() ||
        plan.output.guid.isEmpty() || (first ? !plan.enabled :
            (live.value("path").toString() != path || hash.size() != 64)) ||
        readJson(documentPath).object() != previous)
        return u"설정 경로 또는 저장된 초안을 확인하세요."_s;
    const auto backup = QFileInfo(documentPath).absolutePath() + "/config-backups";
    const auto nodes = plan.document.value("devices").toObject().value(id).toObject().value("nodes").toArray();
    const auto result = writeConfig({path, backup, id, plan.output.guid, snapshotPath, hash,
        live.value("originalHash").toString().toLatin1(), nodes, plan.enabled, true, first, true});
    if (!result.error.isEmpty()) return result.error;
    if (first)
    {
        live["path"] = path;
        live["originalHash"] = QString::fromLatin1(configHash(result.before));
        plan.document["lastBackupOriginal"] = live.value("originalHash");
    }
    live["hash"] = QString::fromLatin1(configHash(result.after));
    plan.document["liveConfig"] = live;
    if (readJson(documentPath).object() == previous && writeJson(documentPath, plan.document)) return {};
    if (result.before != result.after && !replaceConfig(path, backup, result.after, result.before, false).isEmpty())
        return u"저장 및 복원 실패 · 백업을 확인하세요."_s;
    return u"초안 저장 실패 · 이전 설정을 유지합니다."_s;
}
}
