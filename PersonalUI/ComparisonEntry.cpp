#include "MainWindow.h"
#include "ComparisonWindow.h"
#include "ApoConfig.h"
#include "LiveConfigTransaction.h"
#include "PresetStore.h"
#include "SettingsStore.h"
#include <QMessageBox>
#include <QScopedValueRollback>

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
    const auto guid = availableEndpoint(readManager(snapshotPath_), device, true);
    auto expectedDraft = draft();
    const auto reason = validateComparison(nodes_);
    if (!reason.isEmpty())
        QMessageBox::information(this, u"EQ 비교"_s, reason + u" 빈 비교 프리셋으로 시작합니다."_s);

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
        rebuildPresets();
        return u"프리셋 목록을 저장하지 못했습니다. 저장된 TXT를 확인하세요."_s;
    };
    actions.saveSettings = [this](const QJsonObject& preferences) {
        const auto before = data_;
        data_["comparison"] = preferences;
        if (save()) return true;
        data_ = before;
        return false;
    };
    actions.apply = [this, device, path, expected, guid, baseline, expectedDraft, reason,
        revision = expected, pinnedLive = baseline](const QJsonArray& nodes) mutable {
        if (!reason.isEmpty())
            return u"현재 장치에는 범위가 다른 처리가 포함되어 있습니다. 일반 편집기에서 장치 설정을 관리하세요."_s;
        if (!writable_ || key_ != device || !powered(device) || path.isEmpty() || expected.isEmpty() || guid.isEmpty() ||
            baseline.value("path").toString() != path)
            return u"비교를 시작할 때 EQ가 켜진 관리 대상 장치만 적용할 수 있습니다."_s;
        if (live_.applyInFlight || !live_.pendingApplies.isEmpty() ||
            draft() != expectedDraft || data_.value("liveConfig").toObject() != pinnedLive ||
            readJson(documentPath_).object() != data_)
            return u"일반 편집기 또는 적용 상태가 바뀌었습니다. 비교 창을 다시 열어 주세요."_s;
        if (auto reason = validateComparison(nodes); !reason.isEmpty()) return reason;

        const auto originalFile = readConfig(path);
        if (!originalFile.error.isEmpty()) return originalFile.error;
        if (configHash(originalFile.bytes) != revision) return u"실제 설정 파일이 외부에서 변경되었습니다."_s;
        const auto managed = inspectManagedConfig(originalFile.bytes);
        if (!managed.managed || !managed.error.isEmpty() || !managed.blocks.contains(guid.toLower()))
            return u"관리 중인 장치의 EQ 구역을 확인할 수 없습니다."_s;
        const auto currentBlock = managed.blocks.value(guid.toLower()).commands;
        if (const auto activeError = validateComparison(importNodes(currentBlock)); !activeError.isEmpty())
            return u"현재 적용된 EQ에 다른 명령이 포함되어 있습니다. 일반 편집기에서 확인하세요."_s;
        const ConfigWrite request{path, backupDirectory(), device, guid, snapshotPath_, revision,
            pinnedLive.value("originalHash").toString().toLatin1(), nodes, true, true, false};
        const QScopedValueRollback<bool> applying(live_.applyInFlight, true);
        const auto result = writeConfig(request);
        if (!result.error.isEmpty()) return result.error;

        const auto previousData = data_;
        auto entry = expectedDraft;
        entry["nodes"] = nodes;
        entry.remove("preset"); // Applying a working copy must not modify a saved preset.
        auto devices = data_.value("devices").toObject();
        devices[device] = entry;
        data_["devices"] = devices;
        QString error;
        finishApply(path, pinnedLive, pinnedLive.value("devices").toObject(), true, device, entry,
            result.before, result.after, [&](const QString& failure) { error = failure; }, true);
        if (!error.isEmpty())
        {
            data_ = previousData;
            updateLiveControls();
            return error;
        }
        pinnedLive = data_.value("liveConfig").toObject();
        expectedDraft = draft();
        revision = configHash(result.after);
        history_.record(nodes_, false);
        nodes_ = nodes;
        renderedNodes_ = {};
        rebuildNodes();
        rebuildDevicePresets();
        return QString{};
    };
    comparison_ = new ComparisonWindow(this, reason.isEmpty() ? nodes_ : QJsonArray{},
        data_.value("comparison").toObject(), std::move(actions), powered(device), renderId);
    comparison_->setDark(dark_);
    comparison_->showAtInitialGeometry();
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
