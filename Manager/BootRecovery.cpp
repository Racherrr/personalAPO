#include "RegistryRepair.h"
#include "BootRecovery.h"
#include "BootPolicy.h"
#include "BootEnrollment.h"
#include "BootBenchmark.h"
#include <wtsapi32.h>
#include <psapi.h>

namespace manager::boot
{
namespace
{
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;
using Sc = activation::detail::ServiceHandle;
using authorization::Receipt;

bool installed(const fs::path& dir)
{
    wchar_t path[32768]{};
    const DWORD n = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    return !dir.empty() && n && n < ARRAYSIZE(path) &&
        !_wcsicmp(path, (dir / L"PersonalApoRecovery.exe").c_str()) && authorization::protectedObject(path);
}

bool beforeLogin()
{
    DWORD level = 1, count{};
    PWTS_SESSION_INFO_1W sessions{};
    if (!WTSEnumerateSessionsExW(WTS_CURRENT_SERVER_HANDLE, &level, 0, &sessions, &count) || !sessions) return false;
    bool user = false;
    for (DWORD i = 0; i < count; ++i)
        if (sessions[i].SessionId && ((sessions[i].pUserName && sessions[i].pUserName[0]) ||
                sessions[i].State == WTSActive || sessions[i].State == WTSDisconnected))
            user = true;
    WTSFreeMemoryExW(WTSTypeSessionInfoLevel1, sessions, count);
    return inWindow(GetTickCount64(), count != 0, user);
}

// Volatile machine state survives service restarts, logoff, sleep and resume.
bool claimBoot()
{
    HKEY key{};
    DWORD disposition{};
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\PersonalApoBootChecked.v1", 0, nullptr,
        REG_OPTION_VOLATILE, KEY_QUERY_VALUE | KEY_WOW64_64KEY, nullptr, &key, &disposition) != ERROR_SUCCESS) return false;
    RegCloseKey(key);
    return disposition == REG_CREATED_NEW_KEY;
}

int changeService(bool enable, const fs::path& dir)
{
    const auto path = dir / Policy;
    const auto image = L"\"" + (dir / L"PersonalApoRecovery.exe").wstring() + L"\" --boot-service";
    Sc scm(OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT | SC_MANAGER_CREATE_SERVICE), CloseServiceHandle);
    if (!scm) return ERROR_ACCESS_DENIED;
    Sc svc(OpenServiceW(scm.get(), Service, SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS | DELETE), CloseServiceHandle);
    if (!svc && GetLastError() != ERROR_SERVICE_DOES_NOT_EXIST) return ERROR_ACCESS_DENIED;
    if (svc)
    {
        alignas(QUERY_SERVICE_CONFIGW) BYTE data[8192]{};
        auto* info = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(data);
        DWORD bytes{};
        SERVICE_STATUS state{};
        if (!QueryServiceConfigW(svc.get(), info, sizeof(data), &bytes) || !info->lpBinaryPathName ||
            _wcsicmp(info->lpBinaryPathName, image.c_str()) || !QueryServiceStatus(svc.get(), &state) ||
            state.dwCurrentState != SERVICE_STOPPED) return ERROR_BUSY;
    }
    if (!enable)
    {
        if (MessageBoxW(nullptr, L"이 PC의 부팅 자동 복구 권한과 서비스를 제거할까요?",
            L"personalAPO", MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES) return ERROR_CANCELLED;
        if (!DeleteFileW(path.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) return ERROR_ACCESS_DENIED;
        return !svc || DeleteService(svc.get()) ? 0 : ERROR_ACCESS_DENIED;
    }
    if (svc || GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES ||
        GetLastError() != ERROR_FILE_NOT_FOUND) return ERROR_ALREADY_EXISTS;
    std::wstring names;
    int error{};
    const auto policy = enroll(dir, names, error);
    if (policy.empty()) return error;
    const auto prompt = L"이 PC의 모든 계정에 적용되는 부팅 전용 복구 서비스를 설치할까요?\n\n다음 출력 장치만 복구합니다." + names +
        L"\n\n다음 부팅부터 로그인 전에 한 번 확인합니다. 등록이 완전히 사라지면 복구 후 오디오 서비스를 한 번 다시 시작합니다."
        L"\n최근 32회 성능 기록은 이 PC의 사용자들이 볼 수 있습니다. 계정명과 장치명은 기록하지 않습니다.";
    if (MessageBoxW(nullptr, prompt.c_str(), L"personalAPO", MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) != IDYES)
        return ERROR_CANCELLED;
    std::wstring verify;
    if (enroll(dir, verify, error) != policy || verify != names) return ERROR_RETRY;
    // Installation never starts the worker. Mark this kernel session as consumed as well.
    (void)claimBoot();
    svc.reset(CreateServiceW(scm.get(), Service, L"personalAPO Boot Recovery", DELETE, SERVICE_WIN32_OWN_PROCESS,
        SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, image.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr));
    if (!svc) return ERROR_ACCESS_DENIED;
    if (authorization::writeProtectedText(path, policy)) return 0;
    DeleteService(svc.get());
    return ERROR_WRITE_FAULT;
}

struct Candidate
{
    Grant grant;
    Target target;
    ReconstructionPlan plan;
};

class Check
{
public:
    explicit Check(fs::path bin) : dir(std::move(bin)) {}
    Outcome execute(Sample& stats)
    {
        if (!beforeLogin()) return Outcome::deferred;
        if (!authorization::readProtectedText(dir / Policy, policy) || !parse(policy, grants))
            return Outcome::invalidPolicy;
        stats.approved = static_cast<unsigned>(grants.size());
        if (!authorization::recoveryUnblocked(dir) || !repair::installedRuntime(dir)) return Outcome::blocked;

        // Wait only for Windows audio infrastructure, never for a hotplug or a missing registration.
        const auto start = GetTickCount64();
        for (;;)
        {
            if (!beforeLogin()) return Outcome::deferred;
            enumerator.Reset();
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(enumerator.GetAddressOf()))) && enumerator)
            {
                auto status = readAudioStatus(enumerator.Get(), true);
                if (status.outputs.complete && !status.outputs.active.empty())
                {
                    snapshot = std::move(status);
                    break;
                }
            }
            if (GetTickCount64() - start >= 15000) return Outcome::notReady;
            Sleep(500);
        }
        for (const auto& grant : grants)
        {
            const auto* output = uniqueOutput(snapshot, grant.guid);
            Receipt receipt;
            if (!output || pin(dir, grant.guid, receipt) != grant.receipt || receipt.endpoint != output->id ||
                !authorization::available(receipt)) { ++stats.skipped; continue; }
            Target target{Direction::output, receipt.endpoint, receipt.mask};
            target.identity = authorization::receiptIdentity(receipt, grant.guid);
            target.intent = RegistrationIntent::registered;
            if (!matches(target)) { ++stats.skipped; continue; }
            const bool empty = output->apoBinding == Presence::missing && vacant(grant, receipt.mask);
            const auto decision = decide(true, true, output->apoBinding, empty, output->observedSlots, receipt.mask);
            if (decision == Decision::healthy && fxDigest(grant.guid, receipt.mask) == grant.fx)
            { ++stats.healthy; continue; }
            if (decision != Decision::repair) { ++stats.skipped; continue; }
            work.push_back({grant, target, {receipt.mask, 0, grant.guid, grant.fx, receipt.history, {}, true}});
        }
        stats.candidates = static_cast<unsigned>(work.size());
        if (work.empty()) return stats.skipped ? Outcome::skipped : Outcome::healthy;
        Sleep(1000);
        if (!beforeLogin()) return Outcome::deferred;
        DevLifecycleLock lock;
        if (!lock) return Outcome::busy;
        if (!authorization::recoveryUnblocked(dir)) return Outcome::blocked;
        for (const auto& item : work)
            if (!ready(item)) return Outcome::skipped;
        return applyBatch(*this, stats);
    }

    bool reserve() const { return authorization::writeProtectedText(dir / L"repair.blocked", L"boot-r1\n"); }
    bool release() const { return DeleteFileW((dir / L"repair.blocked").c_str()) != FALSE; }
    bool allowed() const { return beforeLogin(); }

    bool reverse(unsigned index) const
    {
        const auto& item = work[index];
        auto repair = adapter(item, nullptr);
        return repair.restoreCommitted(item.plan.expected) && repair.verifyBefore();
    }

    RepairResult write(unsigned index) const
    {
        const auto& item = work[index];
        ComPtr<IMMDevice> device;
        if (!ready(item) || !matches(item.target, &device)) return RepairResult::planChanged;
        auto repair = adapter(item, device.Get());
        return repairSlots(repair, item.plan.expected);
    }

    bool restart(Sample& stats)
    {
        const auto start = GetTickCount64();
        enumerator.Reset();
        const auto result = activation::restartRegisteredAudio(beforeLogin);
        stats.restartMs = GetTickCount64() - start;
        return result.error.empty() && result.unrestored.empty();
    }

    bool verify(unsigned index)
    {
        if (!enumerator && FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator.GetAddressOf())))) return false;
        const auto& item = work[index];
        return valid(item) && adapter(item, nullptr).verifyCommitted(item.plan.expected);
    }

private:
    std::vector<Candidate> work;
    bool matches(const Target& target, ComPtr<IMMDevice>* out = nullptr) const
    {
        ComPtr<IMMDevice> device;
        if (FAILED(enumerator->GetDevice(target.id.c_str(), device.GetAddressOf())) ||
            !sameEndpointId(device.Get(), target.id) || !eligible(device.Get(), Direction::output) ||
            endpointRegistryPath(device.Get(), Direction::output) != endpointPath(target.identity.guid, false) ||
            matchIdentity(true, true, target.identity, readIdentity(device.Get())) != IdentityMatch::exact) return false;
        if (out) *out = std::move(device);
        return true;
    }

    bool valid(const Candidate& item) const
    {
        Receipt receipt;
        std::wstring current;
        const auto status = readAudioStatus(enumerator.Get(), true);
        const auto* output = uniqueOutput(status, item.grant.guid);
        return output && output->id == item.target.id && matches(item.target) &&
            authorization::readProtectedText(dir / Policy, current) && current == policy &&
            pin(dir, item.grant.guid, receipt) == item.grant.receipt &&
            authorization::available(receipt) && repair::installedRuntime(dir);
    }

    bool ready(const Candidate& item) const
    {
        return valid(item) && vacant(item.grant, item.plan.expected) && beforeLogin();
    }

    repair::RegistryRepair adapter(const Candidate& item, IMMDevice* device) const
    {
        return repair::RegistryRepair(endpointPath(item.grant.guid, false) + L"\\FxProperties", device,
            Direction::output, [this, &item] { return ready(item); }, item.plan);
    }

    fs::path dir;
    std::wstring policy;
    std::vector<Grant> grants;
    ComPtr<IMMDeviceEnumerator> enumerator;
    AudioStatus snapshot;
};

void capture(const fs::path& dir)
{
    Sample stats;
    constexpr ULONGLONG unixEpoch = 11644473600ULL;
    stats.utc = authorization::utcSeconds() - unixEpoch;
    stats.uptime = GetTickCount64();
    const auto com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try
    {
        if (SUCCEEDED(com)) stats.result = Check(dir).execute(stats);
    }
    catch (...) { stats.result = Outcome::internalError; }
    if (SUCCEEDED(com)) CoUninitialize();

#ifndef PERSONALAPO_NO_BOOT_BENCHMARK
    stats.elapsed = GetTickCount64() - stats.uptime;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
    {
        const auto ticks = [](FILETIME t) { return (static_cast<ULONGLONG>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        stats.cpuUs = (ticks(kernel) + ticks(user)) / 10;
    }
    PROCESS_MEMORY_COUNTERS memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory))) stats.peakKiB = memory.PeakWorkingSetSize / 1024;
    std::wstring old;
    authorization::readProtectedText(dir / Metrics, old);
    authorization::writeProtectedText(dir / Metrics, append(old, stats));
#endif
}

void WINAPI handler(DWORD) {}
void WINAPI serviceMain(DWORD argc, LPWSTR*)
{
    auto handle = RegisterServiceCtrlHandlerW(Service, handler);
    if (!handle) return;
    SERVICE_STATUS status{};
    status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    status.dwCurrentState = SERVICE_RUNNING;
    if (!SetServiceStatus(handle, &status)) return;
    try
    {
        DWORD session{};
        const auto dir = authorization::bin();
        if (argc == 1 && ProcessIdToSessionId(GetCurrentProcessId(), &session) && !session &&
            recoveryUserSid() == L"S-1-5-18" && installed(dir) && claimBoot()) capture(dir);
    }
    catch (...) { status.dwWin32ExitCode = ERROR_EXCEPTION_IN_SERVICE; }
    status.dwCurrentState = SERVICE_STOPPED;
    SetServiceStatus(handle, &status);
}
}

int dispatch()
{
    SERVICE_TABLE_ENTRYW entries[]{{const_cast<LPWSTR>(Service), serviceMain}, {nullptr, nullptr}};
    return StartServiceCtrlDispatcherW(entries) ? 0 : static_cast<int>(GetLastError());
}

int configure(bool enable, const std::wstring& sid, const std::wstring& session)
{
    DWORD current{};
    const auto dir = authorization::bin();
    if (!installed(dir) || sid.empty() || sid != recoveryUserSid() ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &current) || !current || session != std::to_wstring(current))
        return ERROR_ACCESS_DENIED;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return ERROR_NOT_READY;
    DevLifecycleLock lock;
    const auto result = lock ? changeService(enable, dir) : ERROR_BUSY;
    CoUninitialize();
    return result;
}
}
