#pragma once
#include <windows.h>
#include "AudioServiceRestart.h"
#include <map>
#include <memory>
#include <type_traits>

namespace activation
{
namespace detail
{
using ServiceHandle = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, decltype(&CloseServiceHandle)>;

class ServiceControl
{
public:
    explicit ServiceControl(bool (*allowStop)() = nullptr) : allowStop_(allowStop), manager_(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT), CloseServiceHandle)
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
        const auto service = handle(name);
        if (allowStop_ && !allowStop_()) throw std::wstring(L"Boot recovery window closed.");
        if (!ControlService(service, SERVICE_CONTROL_STOP, &status))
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

    bool (*allowStop_)();
    ServiceHandle manager_;
    std::map<std::wstring, ServiceHandle> handles_;
    ULONGLONG deadline_{};
};
}

inline RestartResult restartRegisteredAudio(bool (*allowStop)() = nullptr)
{
    try
    {
        detail::ServiceControl control(allowStop);
        return restartAudio(control);
    }
    catch (const std::wstring& error) { return {error, {}}; }
}
}
