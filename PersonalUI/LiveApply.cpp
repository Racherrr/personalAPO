#include "MainWindow.h"
#include "Core/Config/ApoConfig.h"
#include "Core/Config/ConfigImport.h"
#include "Core/Config/LiveConfigTransaction.h"
#include "Core/Settings/SettingsStore.h"
#include <QApplication>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QPromise>
#include <QThreadPool>
#include <QSignalBlocker>
#include <QToolButton>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace ui
{
void Window::recoverManagedState()
{
    if (configurationReserved()) return;
    if (!writable_ || live_.applyInFlight) return;
    auto live = data_.value("liveConfig").toObject();
    const auto path = ui::installedConfigPath();
    if (path.isEmpty() || (!live.value("path").toString().isEmpty() && live.value("path").toString() != path)) return;
    const bool recover = live.value("hash").toString().isEmpty();
    if (!recover && !live.contains("unmappedGuids")) return;
    const auto file = ui::readConfig(path);
    if (!file.error.isEmpty()) return;
    const auto hash = QString::fromLatin1(ui::configHash(file.bytes));
    if (!recover && live.value("hash").toString() != hash) return;
    const auto parsed = ui::inspectManagedConfig(file.bytes);
    if (!parsed.managed || !parsed.error.isEmpty()) return;

    auto applied = live.value("devices").toObject();
    auto devices = data_.value("devices").toObject();
    auto unmapped = live.value("unmappedGuids").toArray();
    if (recover)
    {
        applied = {};
        for (const auto& guid : parsed.blocks.keys()) unmapped.append(guid);
        if (live.value("path").toString() != path) live.remove("originalHash");
        live["path"] = path;
        live["hash"] = hash;
    }
    bool changed = recover;
    for (const auto& endpoint : snapshot_.devices)
    {
        const auto guid = endpoint.guid.toLower();
        if (std::count_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(), [&](const Endpoint& item) {
            return item.guid.compare(guid, Qt::CaseInsensitive) == 0;
        }) != 1) continue;
        for (qsizetype i = 0; i < unmapped.size(); ++i)
        {
            if (unmapped.at(i).toString() != guid || !parsed.blocks.contains(guid)) continue;
            auto draft = devices.value(endpoint.key).toObject();
            if (!draft.value("nodes").isArray())
                draft["nodes"] = ui::importNodes(parsed.blocks.value(guid).commands);
            devices[endpoint.key] = draft;
            applied[endpoint.key] = draft.value("preset").toString();
            unmapped.removeAt(i);
            changed = true;
            break;
        }
    }
    if (!changed) return;
    if (unmapped.isEmpty()) live.remove("unmappedGuids");
    else live["unmappedGuids"] = unmapped;
    live["devices"] = applied;
    const auto previous = data_;
    data_["devices"] = devices;
    data_["liveConfig"] = live;
    if (!save()) data_ = previous;
}

void Window::reconcileSavedEdits()
{
    if (configurationReserved()) return;
    if (!writable_ || live_.applyInFlight || !snapshot_.registrationReady) return;
    const auto live = data_.value("liveConfig").toObject();
    const auto expected = live.value("hash").toString().toLatin1();
    const auto path = ui::installedConfigPath();
    if (expected.isEmpty() || path.isEmpty() || live.value("path").toString() != path) return;
    const auto devices = data_.value("devices").toObject();
    const auto eligible = [&](const Endpoint& endpoint) {
        return powered(endpoint.key) && endpoint.slot == u"연결 확인"_s &&
            !live_.startupReconciled.contains(endpoint.key) && !live_.pendingApplies.contains(endpoint.key) &&
            devices.value(endpoint.key).toObject().value("nodes").isArray();
    };
    if (std::none_of(snapshot_.devices.cbegin(), snapshot_.devices.cend(), eligible)) return;
    const auto file = ui::readConfig(path);
    if (!file.error.isEmpty() || ui::configHash(file.bytes) != expected) return;
    const auto stored = ui::inspectManagedConfig(file.bytes);
    if (!stored.managed || !stored.error.isEmpty()) return;
    for (const auto& endpoint : snapshot_.devices)
    {
        if (!eligible(endpoint)) continue;
        live_.startupReconciled.insert(endpoint.key);
        const auto guid = endpoint.guid.toLower();
        if (!stored.blocks.contains(guid)) continue;
        const auto nodes = devices.value(endpoint.key).toObject().value("nodes").toArray();
        const auto candidate = ui::prepareConfig(file.bytes, expected, guid, nodes, true);
        if (!candidate.error.isEmpty())
        {
            live_.liveErrors.insert(endpoint.key, candidate.error);
            reportError(endpoint.name + u" · "_s + candidate.error);
            continue;
        }
        const auto proposed = ui::inspectManagedConfig(candidate.bytes);
        const auto activeCommands = [](const QByteArray& block) {
            QByteArray commands;
            for (const auto& line : block.split('\n'))
            {
                const auto command = line.trimmed();
                if (!command.isEmpty() && !command.startsWith('#')) commands += command + '\n';
            }
            return commands;
        };
        if (activeCommands(stored.blocks.value(guid).commands) != activeCommands(proposed.blocks.value(guid).commands))
            live_.pendingApplies.insert(endpoint.key, {true, true});
    }
    if (!live_.pendingApplies.isEmpty()) live_.applyTimer.start();
}

bool Window::powered(const QString& id) const
{
    return data_.value("liveConfig").toObject().value("devices").toObject().contains(id);
}

void Window::queueApply()
{
    if (configurationReserved()) return;
    if (key_.isEmpty() || (!powered(key_) && live_.writingDevice != key_) ||
        (live_.writingDevice == key_ && !live_.writingEnabled)) return;
    live_.backupIdle.start();
    if (!live_.pendingApplies.contains(key_)) live_.pendingApplies.insert(key_, {true, true});
    if (!live_.applyInFlight) live_.applyTimer.start();
}

void Window::applyPending()
{
    if (configurationReserved()) return;
    if (live_.applyInFlight || live_.pendingApplies.isEmpty()) return;
    const auto* modal = QApplication::activeModalWidget();
    if (modal && modal->objectName() != "VSTPluginFilterGUIDialog") return;
    auto first = live_.pendingApplies.begin();
    const auto id = first.key();
    const auto request = first.value();
    live_.pendingApplies.erase(first);
    applyLive(request.first, id, request.second);
    if (!live_.applyInFlight && !live_.pendingApplies.isEmpty()) live_.applyTimer.start();
    else if (!live_.applyInFlight && live_.closeAfterApply && !QApplication::activeModalWidget()) QTimer::singleShot(0, this, [this] { close(); });
}

void Window::updateLiveControls()
{
    if (comparisonOwnsConfig_) return;
    const auto path = ui::installedConfigPath();
    const auto live = data_.value("liveConfig").toObject();
    const bool validPath = !path.isEmpty() && (live.isEmpty() || live.value("path").toString() == path);
    bool unchanged = validPath;
    if (validPath && !live.isEmpty())
    {
        const auto config = ui::readConfig(path);
        unchanged = config.error.isEmpty() &&
            ui::configHash(config.bytes) == live.value("hash").toString().toLatin1();
    }
    for (const auto& device : snapshot_.devices)
    {
        auto* button = powerButtons_.value(device.key);
        if (!button) continue;
        const bool linked = device.slot == u"연결 확인"_s;
        button->setEnabled(true);
        const QSignalBlocker block(button);
        button->setChecked(linked && snapshot_.registrationReady && unchanged && powered(device.key));
    }
    QString warning;
    if (!validPath && !key_.isEmpty()) warning = u"설치된 로컬 설정 경로를 확인하세요."_s;
    else if (validPath && !unchanged) warning = u"설정 파일이 외부에서 변경되었거나 읽을 수 없습니다."_s;
    if (!warning.isEmpty() && configWarning_ != warning) reportError(warning);
    configWarning_ = warning;
}

void Window::reportError(const QString& message)
{
    // Coalesce failures from the same refresh without nesting event loops in apply callbacks.
    if (auto* alert = findChild<QMessageBox*>("editorError"); alert && alert->isVisible())
    {
        if (!alert->text().contains(message)) alert->setText(alert->text() + "\n\n" + message);
        return;
    }
    auto* alert = new QMessageBox(QMessageBox::Warning, "personalAPO", message, QMessageBox::Ok, this);
    alert->setObjectName("editorError");
    alert->setTextFormat(Qt::PlainText);
    alert->setAttribute(Qt::WA_DeleteOnClose);
    alert->open();
}

void Window::applyLive(bool enabled, const QString& id, bool automatic)
{
    if (configurationReserved()) return;
    if (live_.applyInFlight)
    {
        live_.pendingApplies.insert(id, {enabled, automatic});
        return;
    }
    const auto fail = [this, automatic, id](const QString& reason) {
        const bool notify = !automatic || live_.liveErrors.value(id) != reason;
        if (automatic) live_.liveErrors.insert(id, reason);
        updateLiveControls();
        if (notify) reportError(reason);
    };
    const auto path = ui::installedConfigPath();
    auto live = data_.value("liveConfig").toObject();
    if (path.isEmpty() || !writable_ ||
        (!live.isEmpty() && live.value("path").toString() != path))
    {
        fail(!writable_ ? u"초안 파일을 쓸 수 없어 자동 적용을 시작할 수 없습니다."_s :
            u"설치된 로컬 설정 경로를 확인할 수 없거나 이전 설정 경로와 다릅니다."_s);
        return;
    }
    const auto entry = data_.value("devices").toObject().value(id).toObject();
    const auto latest = readManager(snapshotPath_);
    if (enabled && !latest.registrationReady)
    {
        fail(u"Manager에서 APO 전역 등록을 확인하지 못했습니다. 원본 설치 및 Manager 버전을 확인하세요."_s);
        return;
    }
    const auto guid = availableEndpoint(latest, id, enabled);
    if (guid.isEmpty())
    {
        fail(u"활성 장치의 APO 슬롯 또는 Endpoint GUID를 확인하지 못했습니다."_s);
        return;
    }
    auto applied = live.value("devices").toObject();
    if (!enabled && !applied.contains(id)) { updateLiveControls(); return; }
    const auto backup = backupDirectory();
    const auto expected = live.value("hash").toString().toLatin1();
    const auto originalHash = live.value("originalHash").toString().toLatin1();
    const auto generation = live_.backupGeneration;
    const bool checkpoint = !automatic || live.isEmpty() || !live_.backedGeneration;

    const auto nodes = entry.value("nodes").toArray();
    const auto snapshotPath = snapshotPath_;

    auto* worker = new QFutureWatcher<WriteResult>(this);
    live_.applyInFlight = true;
    live_.writingDevice = id;
    live_.writingEnabled = enabled;
    connect(worker, &QFutureWatcher<WriteResult>::finished, this,
        [this, worker, fail, path, live, applied, enabled, id, entry, generation, checkpoint]() mutable {
            const auto result = worker->result();
            worker->deleteLater();
            if (!result.error.isEmpty()) fail(result.error);
            else
            {
                if (checkpoint && result.before != result.after && generation == live_.backupGeneration)
                    live_.backedGeneration = generation;
                finishApply(path, live, applied, enabled, id, entry, result.before, result.after, fail);
            }
            live_.applyInFlight = false;
            live_.writingDevice.clear();
            if (!live_.pendingApplies.isEmpty()) live_.applyTimer.start();
            else if (live_.closeAfterApply && !QApplication::activeModalWidget()) QTimer::singleShot(0, this, [this] { close(); });
        });
    const ConfigWrite request{path, backup, id, guid, snapshotPath, expected, originalHash,
        nodes, enabled, checkpoint, live.isEmpty()};
    QPromise<WriteResult> promise;
    worker->setFuture(promise.future());
    QThreadPool::globalInstance()->start([request, promise = std::move(promise)]() mutable {
        promise.start();
        promise.addResult(writeConfig(request));
        promise.finish();
    });
}

void Window::finishApply(const QString& path, const QJsonObject& live, QJsonObject applied, bool enabled,
    const QString& id, const QJsonObject& entry, const QByteArray& before, const QByteArray& after,
    const std::function<void(const QString&)>& fail, const QString& auditionCommit)
{
    if (enabled) applied[id] = entry.value("preset").toString();
    auto devices = data_.value("devices").toObject();
    auto draftEntry = devices.value(id).toObject();
    const bool pending = draftEntry.contains("bundlePending");
    if (!enabled) applied.remove(id);
    if (pending)
    {
        draftEntry.remove("bundlePending");
        devices[id] = draftEntry;
        data_["devices"] = devices;
    }
    auto nextLive = live;
    nextLive["path"] = path;
    nextLive["hash"] = QString::fromLatin1(ui::configHash(after));
    nextLive["devices"] = applied;
    if (live.isEmpty()) nextLive["originalHash"] = QString::fromLatin1(ui::configHash(before));
    data_["liveConfig"] = nextLive;
    data_["lastBackupOriginal"] = data_.value("liveConfig").toObject().value("originalHash");
    const bool comparing = !auditionCommit.isEmpty();
    if (comparing) data_["auditionCommit"] = auditionCommit;
    if ((comparing || data_.value("liveConfig").toObject() != live) && !(comparing ? writeJson(documentPath_, data_) : save()))
    {
        if (comparing)
        {
            fail(u"최종 EQ 관리 정보를 저장하지 못했습니다."_s);
            return;
        }
        const auto rollback = after == before ? QString{} : ui::replaceConfig(path, backupDirectory(), after, before, false);
        if (live.isEmpty()) data_.remove("liveConfig");
        else data_["liveConfig"] = live;
        fail(rollback.isEmpty() ? u"관리 정보 저장 실패로 이전 설정을 복원했습니다."_s :
            u"관리 정보 저장 및 설정 복원에 실패했습니다. 백업을 확인하십시오."_s);
        return;
    }
    live_.liveErrors.remove(id);
    updateLiveControls();

}

QString Window::backupDirectory() const { return QFileInfo(documentPath_).absolutePath() + "/config-backups"; }

void Window::restoreOriginal()
{
    if (configurationReserved()) return;
    if (live_.applyInFlight || !live_.pendingApplies.isEmpty())
    {
        QMessageBox::warning(this, "personalAPO", u"설정 적용이 끝난 뒤 다시 복원하세요."_s);
        return;
    }
    const auto live = data_.value("liveConfig").toObject();
    const auto path = ui::installedConfigPath();
    const auto originalHash = live.value("originalHash").toString().toLatin1();
    const auto expected = live.value("hash").toString().toLatin1();
    const auto fail = [this](const QString& message) { QMessageBox::warning(this, "personalAPO", message); };
    if (!writable_ || path.isEmpty() || live.value("path").toString() != path || originalHash.size() != 64 ||
        QByteArray::fromHex(originalHash).toHex() != originalHash || expected.size() != 64)
    {
        fail(u"이 UI가 처음 적용할 때 보관한 원본을 확인할 수 없습니다."_s);
        return;
    }
    const auto original = ui::readConfig(backupDirectory() + '/' + QString::fromLatin1(originalHash) + ".txt");
    const auto current = ui::readConfig(path);
    if (!original.error.isEmpty() || !current.error.isEmpty() || ui::configHash(original.bytes) != originalHash ||
        ui::configHash(current.bytes) != expected)
    {
        fail(u"원본 백업 또는 현재 설정의 내용이 달라 복원을 중단했습니다."_s);
        return;
    }
    if (QMessageBox::question(this, "personalAPO", u"personalAPO가 처음 적용하기 전 설정으로 복원할까요?"_s,
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    if (ui::installedConfigPath() != path) { fail(u"설정 경로가 변경되었습니다."_s); return; }
    const auto result = ui::replaceConfig(path, backupDirectory(), current.bytes, original.bytes, true, originalHash);
    if (!result.isEmpty()) { fail(result); return; }
    data_.remove("liveConfig");
    save();
    updateLiveControls();
}
}
