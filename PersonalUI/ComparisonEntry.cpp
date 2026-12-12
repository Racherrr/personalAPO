#include "MainWindow.h"
#include "ComparisonWindow.h"
#include "AuditionController.h"
#include "Core/Config/ApoConfig.h"
#include "Core/Config/LiveConfigTransaction.h"
#include "Core/Presets/PresetStore.h"
#include "Core/Settings/SettingsStore.h"
#include <QMessageBox>
#include <QFileInfo>
#include <QApplication>
#include <QToolButton>
#include <QTimer>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace ui
{
void Window::openComparison()
{
    if (comparison_)
    {
        if (comparison_->isMinimized()) comparison_->showNormal();
        comparison_->raise();
        comparison_->activateWindow();
        return;
    }
    if (key_.isEmpty()) return;
    if (!writable_ || configurationReserved() || live_.applyInFlight || !live_.pendingApplies.isEmpty())
    {
        QMessageBox::information(this, u"EQ 스튜디오"_s, u"이전 설정 적용이나 복원 결과를 먼저 확인하세요."_s);
        return;
    }
    finishComment();
    const auto device = key_;
    const auto endpointSnapshot = readManager(snapshotPath_);
    QString renderId;
    if (device.startsWith("O:"))
        for (const auto& endpoint : endpointSnapshot.devices)
            if (endpoint.key == device) { renderId = device.mid(2); break; }
    const auto path = installedConfigPath();
    const auto baseline = data_.value("liveConfig").toObject();
    const auto expected = baseline.value("hash").toString().toLatin1();
    const auto guid = availableEndpoint(endpointSnapshot, device, true);
    auto expectedDraft = draft();
    const auto reason = validateComparison(nodes_);
    const auto record = QFileInfo(documentPath_).absolutePath() + "/eq-audition.json";
    QString unavailable = reason;
    if (unavailable.isEmpty() && !baseline.isEmpty() &&
        (baseline.value("path").toString() != path || expected.isEmpty()))
        unavailable = u"EQ 스튜디오를 시작할 설정 경로와 저장 해시를 확인할 수 없습니다."_s;
    std::shared_ptr<AuditionController> controller;
    if (unavailable.isEmpty())
    {
        comparisonOwnsConfig_ = true;
        controller = std::make_shared<AuditionController>(record,
            ConfigWrite{path, backupDirectory(), device, guid, snapshotPath_, expected,
                baseline.value("originalHash").toString().toLatin1(), {}, false, false, false}, powered(device));
        unavailable = controller->error();
        if (!unavailable.isEmpty()) comparisonOwnsConfig_ = false;
        else
        {
            comparisonEndpoint_ = device;
            comparisonGuid_ = guid;
            // Lock editing, not the integrated title bar or native window controls.
            workspace_->setEnabled(false);
            settingsButton_->setEnabled(false);
        }
    }

    ComparisonWindow::Actions actions;
    actions.presets = [this] { return presets(); };
    actions.savePreset = [this](const QString& name, const QJsonArray& nodes, const QJsonObject& observed, bool saveAs) {
        if (!writable_) return u"프리셋 저장을 사용할 수 없습니다."_s;
        const auto previous = presets();
        auto preset = previous.value(name).toObject();
        if (saveAs ? previous.contains(name) : preset.isEmpty() || preset != observed)
            return u"저장된 프리셋이 변경되었습니다. 다시 불러오거나 다른 이름으로 저장하세요."_s;
        preset["nodes"] = nodes;
        preset.remove("sourceBytes");
        // Comparison drafts are ordinary EQ only. Older source bytes remain in the
        // original preset until the user explicitly elects to save this version.
        const auto output = savePresetText(dataDirectory() + "/presets", name, preset, saveAs);
        if (!output.error.isEmpty()) return output.error;
        auto all = previous;
        all[name] = output.preset;
        if (storePresets(all)) return QString{};
        data_["presets"] = previous;
        rebuildDevicePresets();
        return u"프리셋 목록을 저장하지 못했습니다. 저장된 TXT를 확인하세요."_s;
    };
    actions.saveSettings = [this](const QJsonObject& preferences) {
        const auto before = data_;
        data_["comparison"] = preferences;
        if (save()) return true;
        data_ = before;
        return false;
    };
    actions.audition = [controller, this, unavailable](AuditionEdit edit) {
        if (controller && unavailable.isEmpty()) controller->submit(std::move(edit));
        else if (comparison_) comparison_->auditionFinished(unavailable);
    };
    actions.restore = [this, controller, record] {
        const auto result = controller ? controller->close(readJson(documentPath_).object()) : QString{};
        comparisonOwnsConfig_ = false;
        comparisonEndpoint_.clear();
        comparisonGuid_.clear();
        configurationRecoveryBlocked_ = !result.isEmpty() || AuditionJournal::exists(record);
        workspace_->setEnabled(true);
        settingsButton_->setEnabled(true);
        updateLiveControls();
        return result;
    };
    actions.apply = [this, controller, device, path, expectedDraft, unavailable, record, pinnedLive = baseline]
        (const QJsonArray& nodes) mutable {
        if (!controller || !unavailable.isEmpty()) return unavailable;
        if (!writable_ || !comparisonOwnsConfig_ || key_ != device || draft() != expectedDraft ||
            data_.value("liveConfig").toObject() != pinnedLive || readJson(documentPath_).object() != data_)
            return u"일반 편집기 또는 적용 상태가 바뀌었습니다. EQ 스튜디오를 다시 열어 주세요."_s;

        const auto commit = controller->stageCommit(nodes);
        if (!commit.write.error.isEmpty()) return commit.write.error;

        const auto previousData = data_;
        auto entry = expectedDraft;
        entry["nodes"] = nodes;
        entry.remove("preset");
        auto devices = data_.value("devices").toObject();
        devices[device] = entry;
        data_["devices"] = devices;
        QString error;
        finishApply(path, pinnedLive, pinnedLive.value("devices").toObject(), true, device, entry,
            commit.write.before, commit.write.after, [&](const QString& failure) { error = failure; }, commit.token);
        if (!error.isEmpty())
        {
            data_ = previousData;
            const auto restored = controller->close(readJson(documentPath_).object());
            configurationRecoveryBlocked_ = !restored.isEmpty() || AuditionJournal::exists(record);
            updateLiveControls();
            return restored.isEmpty() ? error + u" 이전 설정을 복원했습니다. EQ 스튜디오를 다시 열어 주세요."_s : error + ' ' + restored;
        }
        const auto cleanup = controller->confirmCommit();
        if (!cleanup.isEmpty())
        {
            configurationRecoveryBlocked_ = AuditionJournal::exists(record);
            QMessageBox::warning(this, u"EQ 적용"_s, u"최종 설정을 저장했습니다. 추가 청음을 중단합니다. "_s + cleanup);
        }
        pinnedLive = data_.value("liveConfig").toObject();
        expectedDraft = draft();
        history_.record(nodes_, false);
        nodes_ = nodes;
        renderedNodes_ = {};
        rebuildNodes();
        rebuildDevicePresets();
        return QString{};
    };
    comparison_ = new ComparisonWindow(this, reason.isEmpty() ? nodes_ : QJsonArray{},
        data_.value("comparison").toObject(), std::move(actions), powered(device), renderId);
    if (controller && unavailable.isEmpty())
    {
        const auto view = comparison_;
        controller->finished = [view](const QString& error) { if (view) view->auditionFinished(error); };
    }
    else comparison_->auditionFinished(unavailable);
    connect(comparison_, &QObject::destroyed, this, [this] {
        // Wait until the owned window and its modal confirmation are gone.
        QTimer::singleShot(0, this, [this] {
            if (!comparison_ && isVisible() && !isMinimized() && !managerRequestedExit_ &&
                !live_.closeAfterApply && !QApplication::activeModalWidget())
            {
                // Do not leave a stale native mouse capture or a disabled owner after a modal close.
#ifdef Q_OS_WIN
                const auto owner = reinterpret_cast<HWND>(winId());
                if (isEnabled() && !IsWindowEnabled(owner)) EnableWindow(owner, TRUE);
                if (GetCapture() == owner) ReleaseCapture();
#endif
                raise();
                activateWindow();
            }
        });
    });
    comparison_->setDark(dark_);
    comparison_->showAtInitialGeometry();
}

void Window::checkComparisonEndpoint()
{
    if (!comparison_ || !comparisonOwnsConfig_ || !snapshot_.ready || snapshot_.deviceReadIncomplete) return;
    if (availableEndpoint(snapshot_, comparisonEndpoint_, true) != comparisonGuid_)
        comparison_->stopAuditionForDeviceChange();
}

bool Window::closeComparison()
{
    return !comparison_ || comparison_->close();
}

void Window::themeComparison()
{
    if (comparison_) comparison_->setDark(dark_);
}
}
