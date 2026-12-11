#include "AuditionController.h"
#include "Core/Config/ApoConfig.h"
#include "Core/Devices/ManagerClient.h"
#include <QMetaObject>
#include <mutex>
#include <optional>
#ifdef Q_OS_WIN
#include "../Manager/DevLifecycleLock.h"
#endif

using namespace Qt::StringLiterals;

namespace ui
{
struct AuditionController::Worker
{
    Worker(ConfigWrite pinned, std::function<bool()> validator) : scope(std::move(pinned)), verify(std::move(validator)) {}
    bool available() const
    {
        if (verify) return verify();
        const auto snapshot = readManager(scope.snapshotPath);
        return snapshot.ready && !snapshot.deviceReadIncomplete && !scope.guid.isEmpty() &&
            installedConfigPath() == scope.path && availableEndpoint(snapshot, scope.id, true) == scope.guid;
    }

    AuditionJournal journal;
    const ConfigWrite scope;
    const std::function<bool()> verify;
    std::mutex lock;
    std::optional<AuditionEdit> pending;
    bool queued{};
    quint64 generation{};
    bool open{};
#ifdef Q_OS_WIN
    std::unique_ptr<manager::DevLifecycleLock> lifecycle;
#endif
};

AuditionController::AuditionController(const QString& record, ConfigWrite scope, bool powered, std::function<bool()> verify)
    : state_(std::make_unique<Worker>(std::move(scope), std::move(verify))), executor_(new QObject)
{
    executor_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, executor_, &QObject::deleteLater);
    thread_.start();
    QMetaObject::invokeMethod(executor_, [this, record, powered] {
        if (!state_->available())
        {
            error_ = u"선택한 장치의 활성 APO 등록과 설정 경로를 확인할 수 없습니다."_s;
            return;
        }
#ifdef Q_OS_WIN
        state_->lifecycle = std::make_unique<manager::DevLifecycleLock>();
        if (!*state_->lifecycle)
        {
            state_->lifecycle.reset();
            error_ = u"다른 등록·복구·설정 작업이 끝난 뒤 다시 시도하세요."_s;
            return;
        }
#endif
        error_ = state_->journal.begin(record, state_->scope, powered);
        state_->open = error_.isEmpty();
#ifdef Q_OS_WIN
        if (!state_->open) state_->lifecycle.reset();
#endif
    }, Qt::BlockingQueuedConnection);
}

AuditionController::~AuditionController()
{
    // A teardown that bypasses the window close event leaves the durable
    // record for startup, where the persisted commit witness is available.
    {
        const std::lock_guard guard(state_->lock);
        state_->pending.reset();
        ++state_->generation;
    }
    QMetaObject::invokeMethod(executor_, [this] {
        state_->open = false;
#ifdef Q_OS_WIN
        state_->lifecycle.reset();
#endif
    }, Qt::BlockingQueuedConnection);
    thread_.quit();
    thread_.wait();
}

void AuditionController::submit(AuditionEdit edit)
{
    if (!error_.isEmpty()) { if (finished) finished(error_); return; }
    {
        const std::lock_guard guard(state_->lock);
        state_->pending = std::move(edit);
        ++state_->generation;
        if (state_->queued) return;
        state_->queued = true;
    }
    QMetaObject::invokeMethod(executor_, [this] {
        std::optional<AuditionEdit> request;
        quint64 generation{};
        {
            const std::lock_guard guard(state_->lock);
            state_->queued = false;
            request.swap(state_->pending);
            generation = state_->generation;
        }
        if (!request || !state_->open) return;
        const auto error = state_->available() ? state_->journal.audition(*request) :
            u"비교 장치가 연결 해제되었거나 등록 상태가 변경되었습니다."_s;
        QMetaObject::invokeMethod(this, [this, generation, error] {
            {
                const std::lock_guard guard(state_->lock);
                if (generation != state_->generation) return;
            }
            if (finished) finished(error);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

AuditionCommit AuditionController::stageCommit(const QJsonArray& nodes)
{
    if (!error_.isEmpty()) return {{error_, {}, {}}, {}};
    {
        const std::lock_guard guard(state_->lock);
        state_->pending.reset();
        ++state_->generation;
    }
    AuditionCommit result;
    QMetaObject::invokeMethod(executor_, [&] {
        result = state_->open && state_->available() ? state_->journal.stageCommit(nodes) :
            AuditionCommit{{u"적용할 장치 또는 비교 세션을 확인할 수 없습니다."_s, {}, {}}, {}};
    }, Qt::BlockingQueuedConnection);
    return result;
}

QString AuditionController::confirmCommit()
{
    QMetaObject::invokeMethod(executor_, [this] {
        error_ = state_->journal.confirmCommit();
    }, Qt::BlockingQueuedConnection);
    return error_;
}

QString AuditionController::close(const QJsonObject& committed)
{
    {
        const std::lock_guard guard(state_->lock);
        state_->pending.reset();
        ++state_->generation;
    }
    QString result;
    QMetaObject::invokeMethod(executor_, [this, &result, &committed] {
        if (!state_->open) return;
        result = state_->journal.restore(committed);
        state_->open = false;
#ifdef Q_OS_WIN
        state_->lifecycle.reset();
#endif
    }, Qt::BlockingQueuedConnection);
    if (error_.isEmpty()) error_ = result.isEmpty() ? u"비교 세션이 종료되었습니다."_s : result;
    return result;
}
}
