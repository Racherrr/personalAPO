#include "stdafx.h"
#include "RegistrationActivation.h"
#include "NativeAudioRestart.h"
#include "../Manager/RecoveryAuthorization.h"
#include "../Manager/IdentityProperties.h"
#include "../Manager/SlotRepair.h"
#include <wrl/client.h>
#include <helpers/RegistryHelper.h>

#include <QScopeGuard>
#include <mmdeviceapi.h>
#include <map>
#include <memory>
#include <type_traits>
#include <utility>

namespace activation
{
bool confirmRegistration(QWidget* parent, qsizetype count)
{
    return QMessageBox::question(parent, QStringLiteral("장치 등록 변경"),
        QStringLiteral("선택한 %1개 장치의 변경을 적용할까요? 등록이 변경되면 오디오 서비스를 한 번 다시 시작합니다. 재생·녹음·통화가 잠시 중단됩니다.").arg(count),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
}

bool activeEndpoint(const QString& guid, bool capture)
{
    const std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\" +
        std::wstring(capture ? L"Capture\\" : L"Render\\") + guid.toStdWString();
    DWORD state{}, bytes = sizeof(state);
    return RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"DeviceState",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &state, &bytes) == ERROR_SUCCESS &&
        state == DEVICE_STATE_ACTIVE;
}

bool sameSettings(const DeviceAPOInfo::InstallState& a, const DeviceAPOInfo::InstallState& b)
{
    return a.installPreMix == b.installPreMix && a.installPostMix == b.installPostMix &&
        a.useOriginalAPOPreMix == b.useOriginalAPOPreMix && a.useOriginalAPOPostMix == b.useOriginalAPOPostMix &&
        a.autoAdjust == b.autoAdjust && a.installMode == b.installMode &&
        a.allowSilentBufferModification == b.allowSilentBufferModification;
}

namespace
{
bool loadRegistration(const EndpointChange& endpoint, DeviceAPOInfo& info)
{
    if (!activeEndpoint(endpoint.guid, endpoint.capture) || !info.load(endpoint.guid.toStdWString()) ||
        info.isInput() != endpoint.capture || info.isInstalled() != endpoint.installed)
        return false;
    if (!endpoint.installed) return true;
    const auto& state = info.getCurrentInstallState();
    const bool postMix = endpoint.settings.installPostMix && !endpoint.capture;
    // SFX is shared by MFX and EFX when no post-mix APO is installed.
    const auto mode = [postMix](DeviceAPOInfo::InstallMode value) {
        return !postMix && value == DeviceAPOInfo::INSTALL_SFX_EFX ? DeviceAPOInfo::INSTALL_SFX_MFX : value;
    };
    return state.installPreMix == endpoint.settings.installPreMix && state.installPostMix == postMix &&
        mode(state.installMode) == mode(endpoint.settings.installMode);
}

// Record only a uniquely re-read, active endpoint after the upstream transaction.
bool recordInstallation(const std::filesystem::path& path, const EndpointChange& change, DeviceAPOInfo& after)
{
    using Microsoft::WRL::ComPtr;
    const auto apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(apartment) && apartment != RPC_E_CHANGED_MODE) return false;
    const auto releaseApartment = qScopeGuard([&] { if (SUCCEEDED(apartment)) CoUninitialize(); });
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDeviceCollection> endpoints;
    UINT count{};
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator.GetAddressOf()))) ||
        FAILED(enumerator->EnumAudioEndpoints(change.capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, endpoints.GetAddressOf())) ||
        FAILED(endpoints->GetCount(&count))) return false;
    const auto state = after.getCurrentInstallState();
    manager::authorization::Receipt record;
    if (state.installPreMix) record.mask |= state.installMode == DeviceAPOInfo::INSTALL_LFX_GFX ? 1 : 4;
    if (state.installPostMix && !change.capture)
        record.mask |= state.installMode == DeviceAPOInfo::INSTALL_LFX_GFX ? 2 :
            state.installMode == DeviceAPOInfo::INSTALL_SFX_MFX ? 8 : 16;
    if (!manager::knownMode(record.mask, change.capture)) return true; // manual-only mode
    record.sid = recoveryUserSid();
    if (record.sid.empty()) return false;
    for (UINT n = 0; n < count; ++n)
    {
        ComPtr<IMMDevice> device;
        if (FAILED(endpoints->Item(n, device.GetAddressOf()))) return false;
        const auto identity = manager::readIdentity(device.Get());
        if (QString::fromStdWString(identity.guid).compare(change.guid, Qt::CaseInsensitive)) continue;
        if (!record.endpoint.empty()) return false;
        LPWSTR raw{};
        if (FAILED(device->GetId(&raw))) return false;
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> id(raw, CoTaskMemFree);
        if (!raw) return false;
        record.endpoint = raw;
        record.history = manager::historyDigest(identity.guid);
        if (record.history.empty()) return true; // unavailable history permits manual registration only
        record.stable = identity.stable;
        record.container = identity.container;
        record.parent = identity.parent;
        record.physical = identity.physical;
        record.hardware = identity.hardware;
        record.interfaceId = identity.interfaceId;
        record.unique = identity.unique;
        record.serial = identity.serial;
    }
    return !record.endpoint.empty() && manager::authorization::save(path, record);
}

}

bool changeRegistration(DeviceAPOInfo& before, EndpointChange& endpoint)
{
    const auto path = manager::authorization::receiptPath(manager::authorization::bin(),
        endpoint.guid.toStdWString(), endpoint.capture);
    if (path.empty() || (!DeleteFileW(path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND))
        throw RegistryException(L"Could not invalidate the previous recovery receipt. Registration was not started.");
    const bool installed = before.isInstalled();
    const auto original = before.getCurrentInstallState();
    const auto preChild = before.getPreMixChildGuid();
    const auto postChild = before.getPostMixChildGuid();
    const bool enhancementsDisabled = before.isEnhancementsDisabled();
    before.getSelectedInstallState() = endpoint.settings;
    if (endpoint.installed && !installed) before.install();
    else if (!endpoint.installed && installed) before.uninstall();
    else if (endpoint.installed && !sameSettings(original, endpoint.settings)) before.reinstall();

    DeviceAPOInfo after;
    if (!loadRegistration(endpoint, after))
        throw RegistryException(L"Could not verify the requested APO registration.");
    endpoint.receiptFailed = after.isInstalled() && !recordInstallation(path, endpoint, after);
    return installed != after.isInstalled() || (installed &&
        (!sameSettings(original, after.getCurrentInstallState()) ||
            enhancementsDisabled != after.isEnhancementsDisabled() ||
            preChild != after.getPreMixChildGuid() || postChild != after.getPostMixChildGuid()));
}

int finishRegistration(QWidget* parent, const QList<EndpointChange>& changes,
    int unchanged, const QStringList& failures)
{
    QString summary = QStringLiteral("장치 등록 상태 · 변경 확인 %1개, 변경 없음 %2개, 실패 또는 확인 불가 %3개")
        .arg(changes.size()).arg(unchanged).arg(failures.size());
    QStringList details = failures;
    bool restartFailed = false;
    if (offerRestart(static_cast<unsigned>(changes.size())))
    {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const auto cursor = qScopeGuard([] { QApplication::restoreOverrideCursor(); });
        const auto result = restartRegisteredAudio();
        summary += result.error.empty() ? QStringLiteral("\n오디오 서비스 다시 시작 완료.")
            : QStringLiteral("\n오디오 서비스 다시 시작 실패. 서비스 상태를 확인하세요.");
        restartFailed = !result.error.empty();
        if (restartFailed) details.append(QString::fromStdWString(result.error));
        for (const auto& service : result.unrestored)
            details.append(QStringLiteral("이전 실행 상태 복원 미확인 · %1").arg(QString::fromStdWString(service)));
        for (const auto& endpoint : changes)
        {
            try
            {
                DeviceAPOInfo after;
                if (loadRegistration(endpoint, after)) continue;
            }
            catch (RegistryException& error)
            {
                details.append(QString::fromStdWString(error.getMessage()));
            }
            details.append(endpoint.name + QStringLiteral(" · 다시 시작 후 등록 상태 확인 불가"));
            restartFailed = true;
        }
        summary += QStringLiteral("\nAPO 초기화와 실제 음향 적용은 아직 확인되지 않았습니다.");
    }
    QMessageBox outcome(details.isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
        QStringLiteral("장치 등록"), summary, QMessageBox::Ok, parent);
    if (!details.isEmpty()) outcome.setDetailedText(details.join('\n'));
    outcome.exec();
    return !failures.isEmpty() ? 2 : restartFailed ? 3 : 0;
}
}
