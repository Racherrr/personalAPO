#include "LiveConfigTransaction.h"
#include "ApoConfig.h"
#ifdef Q_OS_WIN
#include "Manager/DevLifecycleLock.h"
#endif
#include "Core/Devices/ManagerClient.h"

using namespace Qt::StringLiterals;

namespace ui
{
WriteResult writeConfig(const ConfigWrite& request)
{
#ifdef Q_OS_WIN
    manager::DevLifecycleLock lifecycle;
    if (!lifecycle) return WriteResult{u"장치 등록 또는 복구가 진행 중입니다. 완료 후 다시 적용하세요."_s, {}, {}};
#endif
    const auto current = readConfig(request.path);
    if (!current.error.isEmpty()) return WriteResult{current.error, {}, {}};
    // A cold shortcut cannot reconstruct missing metadata for existing device blocks.
    if (request.first && request.requireDefaultOutput && inspectManagedConfig(current.bytes).managed)
        return WriteResult{u"편집기를 열어 기존 EQ 설정을 먼저 확인하세요."_s, {}, {}};
    const auto result = prepareConfig(current.bytes, request.expected, request.guid, request.nodes, request.enabled);
    if (!result.error.isEmpty()) return WriteResult{result.error, {}, {}};
    if ((request.requireDefaultOutput && !defaultOutputMatches(request.id)) ||
        installedConfigPath() != request.path || availableEndpoint(readManager(request.snapshotPath), request.id, request.enabled) != request.guid)
        return WriteResult{u"설정 경로 또는 장치 상태가 변경되었습니다."_s, {}, {}};
    const auto error = current.bytes == result.bytes ? QString{} :
        replaceConfig(request.path, request.backup, current.bytes, result.bytes, request.checkpoint,
            request.first ? configHash(current.bytes) : request.originalHash);
    return WriteResult{error, current.bytes, result.bytes};
}
}
