#include "stdafx.h"
#include "RegistrationActivation.h"
#include "AudioServiceRestart.h"
#include <helpers/RegistryHelper.h>

#include <QScopeGuard>
#include <mmdeviceapi.h>
#include <map>
#include <memory>
#include <type_traits>
#include <utility>

namespace activation
{
namespace
{
using ServiceHandle = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, decltype(&CloseServiceHandle)>;

class ServiceControl
{
public:
    ServiceControl() : manager_(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT), CloseServiceHandle)
    {
        if (!manager_) fail(L"SCM", L"OpenSCManager", GetLastError());
    }

    void beginPhase() { deadline_ = GetTickCount64() + 20000; }

    ServiceState settled(const std::wstring& name)
    {
        for (;;)
        {
            const auto state = query(name);
            if (state != ServiceState::pending) return state;
            pause(name);
        }
    }

    std::vector<std::wstring> dependents(const std::wstring& name)
    {
        const auto service = handle(name);
        DWORD bytes{}, count{};
        if (EnumDependentServicesW(service, SERVICE_ACTIVE, nullptr, 0, &bytes, &count)) return {};
        const auto error = GetLastError();
        if (error != ERROR_MORE_DATA) fail(name, L"EnumDependentServices", error);
        // The SCM supplies a bounded, aligned array followed by strings.
        std::vector<ENUM_SERVICE_STATUSW> storage((bytes + sizeof(ENUM_SERVICE_STATUSW) - 1) / sizeof(ENUM_SERVICE_STATUSW));
        if (!EnumDependentServicesW(service, SERVICE_ACTIVE, storage.data(), bytes, &bytes, &count))
            fail(name, L"EnumDependentServices", GetLastError());
        std::vector<std::wstring> result;
        for (DWORD index = 0; index < count; ++index) result.emplace_back(storage[index].lpServiceName);
        return result;
    }

    void stop(const std::wstring& name)
    {
        checkDeadline(name);
        SERVICE_STATUS status{};
        if (!ControlService(handle(name), SERVICE_CONTROL_STOP, &status))
            fail(name, L"ControlService(STOP)", GetLastError());
    }

    void start(const std::wstring& name)
    {
        // Even after the restoration wait budget expires, request a start for each stopped service.
        if (!StartServiceW(handle(name), 0, nullptr))
        {
            const auto error = GetLastError();
            if (error != ERROR_SERVICE_ALREADY_RUNNING) fail(name, L"StartService", error);
        }
    }

    void waitFor(const std::wstring& name, ServiceState expected)
    {
        for (;;)
        {
            const auto state = query(name);
            if (state == expected) return;
            if (state == ServiceState::paused) throw name + L": service became paused.";
            pause(name);
        }
    }

private:
    static void fail(const std::wstring& name, const wchar_t* operation, DWORD code)
    {
        throw name + L": " + operation + L" (Win32 " + std::to_wstring(code) + L")";
    }

    void checkDeadline(const std::wstring& name) const
    {
        if (GetTickCount64() >= deadline_) fail(name, L"Service transition timeout", ERROR_TIMEOUT);
    }

    void pause(const std::wstring& name) const
    {
        checkDeadline(name);
        Sleep(100);
    }

    SC_HANDLE handle(const std::wstring& name)
    {
        const auto existing = handles_.find(name);
        if (existing != handles_.end()) return existing->second.get();
        ServiceHandle service(OpenServiceW(manager_.get(), name.c_str(), SERVICE_QUERY_STATUS |
            SERVICE_ENUMERATE_DEPENDENTS | SERVICE_START | SERVICE_STOP), CloseServiceHandle);
        if (!service) fail(name, L"OpenService", GetLastError());
        return handles_.emplace(name, std::move(service)).first->second.get();
    }

    ServiceState query(const std::wstring& name)
    {
        SERVICE_STATUS_PROCESS status{};
        DWORD bytes{};
        if (!QueryServiceStatusEx(handle(name), SC_STATUS_PROCESS_INFO,
                reinterpret_cast<BYTE*>(&status), sizeof(status), &bytes))
            fail(name, L"QueryServiceStatusEx", GetLastError());
        switch (status.dwCurrentState)
        {
        case SERVICE_RUNNING: return ServiceState::running;
        case SERVICE_STOPPED: return ServiceState::stopped;
        case SERVICE_PAUSED: return ServiceState::paused;
        default: return ServiceState::pending;
        }
    }

    ServiceHandle manager_;
    std::map<std::wstring, ServiceHandle> handles_;
    ULONGLONG deadline_{};
};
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

}

bool changeRegistration(DeviceAPOInfo& before, const EndpointChange& endpoint)
{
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
        QMessageBox confirm(QMessageBox::Question, QStringLiteral("오디오 다시 시작"),
            summary + QStringLiteral("\n\n장치 등록 정보가 변경되었습니다. APO 초기화는 아직 확인되지 않았습니다. "
                "Windows 재부팅 없이 변경사항을 반영하도록 오디오 서비스를 다시 시작할 수 있습니다. "
                "재생, 녹음 및 통화가 일시적으로 중단될 수 있습니다. 지금 다시 시작할까요?"),
            QMessageBox::NoButton, parent);
        auto* restart = confirm.addButton(QStringLiteral("다시 시작"), QMessageBox::AcceptRole);
        auto* later = confirm.addButton(QStringLiteral("나중에"), QMessageBox::RejectRole);
        confirm.setDefaultButton(later);
        confirm.setEscapeButton(later);
        if (!failures.isEmpty()) confirm.setDetailedText(failures.join('\n'));
        confirm.exec();
        if (confirm.clickedButton() == restart)
        {
            RestartResult result;
            {
                QApplication::setOverrideCursor(Qt::WaitCursor);
                const auto cursor = qScopeGuard([] { QApplication::restoreOverrideCursor(); });
                try
                {
                    ServiceControl control;
                    result = restartAudio(control);
                }
                catch (const std::wstring& error) { result.error = error; }
            }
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
        }
        else summary += QStringLiteral("\n오디오 다시 시작 보류. 확인된 등록 변경은 유지됩니다.");
        summary += QStringLiteral("\nAPO 초기화와 실제 음향 적용은 아직 확인되지 않았습니다.");
    }
    QMessageBox outcome(details.isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
        QStringLiteral("장치 등록"), summary, QMessageBox::Ok, parent);
    if (!details.isEmpty()) outcome.setDetailedText(details.join('\n'));
    outcome.exec();
    return !failures.isEmpty() ? 2 : restartFailed ? 3 : 0;
}
}
