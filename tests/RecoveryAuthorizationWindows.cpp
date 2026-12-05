// Uses a private volatile HKCU fixture; run in an ordinary x64 Developer PowerShell.
#include "../Manager/RecoveryAuthorization.h"
#include <cassert>
#include <shellapi.h>

int wmain()
{
    using namespace manager::authorization;
    assert(receiptPath(L"C:\\protected", L"..\\outside", false).empty());
    assert(receiptPath({}, L"{00000000-0000-0000-0000-000000000001}", true).empty());
    const std::wstring guid = L"{00000000-0000-0000-0000-000000000001}";
    assert(receiptPath(L"C:\\protected", guid, true) != receiptPath(L"C:\\protected", guid, false));
    Receipt denied;
    denied.attempts = 2;
    assert(!available(denied));
    denied.attempts = 1;
    denied.last = utcSeconds();
    assert(!available(denied));
    denied.last -= 31;
    assert(available(denied));
    denied.last = utcSeconds() + 100;
    assert(!available(denied));
    assert(!protectedObject(fs::temp_directory_path()));
    assert(!protectedObject(fs::temp_directory_path(), true));
    assert(sameRecoveryUserSession(GetCurrentProcessId()));
    assert(!sameRecoveryUserSession(0));
    Receipt arbitrary;
    assert(!load(fs::temp_directory_path() / L"nonexistent-untrusted.r1", arbitrary));
    assert(!bound(arbitrary, 3, L"endpoint", guid, {}));
    const auto receipt = std::wstring(L"R1-v1\n3 1 32\nS-1-5-21-1\nendpoint\n") +
        std::wstring(8, L'\n') + std::wstring(64, L'a') + L'\n';
    assert(decodeReceipt(receipt, arbitrary) && arbitrary.mask == 3 && arbitrary.attempts == 1);
    auto malformed = receipt;
    malformed.replace(6, 1, L"-3");
    assert(!decodeReceipt(malformed, arbitrary) && arbitrary.mask == 3);
    malformed = receipt;
    malformed[malformed.size() - 2] = L'X';
    assert(!decodeReceipt(malformed, arbitrary));
    assert(!decodeReceipt(receipt + L"unexpected", arbitrary));
    assert(!decodeReceipt(std::wstring(65536, L'x'), arbitrary));
    assert(!recoveryUnblocked({}));
    const std::wstring opaque = L"endpoint with spaces \" and trailing slash\\";
    const auto command = L"helper.exe " + quoteRecoveryArgument(opaque) + L" SID";
    int arguments{};
    const auto parsed = CommandLineToArgvW(command.c_str(), &arguments);
    assert(parsed && arguments == 3 && parsed[1] == opaque);
    LocalFree(parsed);
    Receipt prior;
    prior.sid = L"approving SID";
    prior.endpoint = L"opaque ID";
    prior.mask = 1;
    prior.history.assign(64, L'a');
    prior.attempts = 2;
    auto observed = prior;
    observed.parent = L"new optional evidence";
    assert(sameScope(prior, observed, guid));
    observed.mask = 4;
    assert(!sameScope(prior, observed, guid));
    observed = prior;
    observed.sid = L"other user";
    assert(!sameScope(prior, observed, guid));
    observed = prior;
    observed.history[0] = L'b';
    assert(!sameScope(prior, observed, guid));

    GUID random{};
    wchar_t suffix[39]{};
    assert(SUCCEEDED(CoCreateGuid(&random)) && StringFromGUID2(random, suffix, 39));
    const auto fixture = std::wstring(L"Software\\personalAPO-DigestTest-") + suffix;
    HKEY raw{};
    assert(RegCreateKeyExW(HKEY_CURRENT_USER, fixture.c_str(), 0, nullptr, REG_OPTION_VOLATILE,
        KEY_ALL_ACCESS, nullptr, &raw, nullptr) == ERROR_SUCCESS);
    const auto write = [&](const wchar_t* name, DWORD type, const wchar_t* text, DWORD bytes) {
        assert(RegSetValueExW(raw, name, 0, type, reinterpret_cast<const BYTE*>(text), bytes) == ERROR_SUCCESS);
    };
    const auto emptyFx = manager::registryDigest(raw, {}, true);
    assert(emptyFx.size() == 64 && manager::registryDigest(raw).empty());
    constexpr wchar_t original[] = L"recorded child";
    write(L"OEM", REG_SZ, original, sizeof(original));
    const auto digest = manager::registryDigest(raw);
    const auto protectedDigest = manager::registryDigest(raw, {}, true);
    assert(digest.size() == 64 && protectedDigest.size() == 64);
    write(L"Added", REG_SZ, original, sizeof(original));
    assert(manager::registryDigest(raw, {L"Added"}) == digest);
    assert(manager::registryDigest(raw, {L"Added"}, true) == protectedDigest);
    assert(manager::registryDigest(raw) != digest);
    assert(manager::registryDigest(raw, {L"Added", L"OEM"}, true) == emptyFx);
    write(L"OEM", REG_BINARY, original, sizeof(original));
    assert(manager::registryDigest(raw, {L"Added"}) != digest);
    RegCloseKey(raw);
    assert(RegDeleteKeyW(HKEY_CURRENT_USER, fixture.c_str()) == ERROR_SUCCESS);
}
