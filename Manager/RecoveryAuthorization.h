#pragma once
#include "RecoveryIdentity.h"
#include "DeviceIdentity.h"
#include "InstallHistory.h"
#include <objbase.h>
#include <aclapi.h>
#include <filesystem>
#include <sstream>
#include <vector>
#include <algorithm>

namespace manager::authorization
{
namespace fs = std::filesystem;
inline bool trustedSid(PSID sid)
{
    return sid && (IsWellKnownSid(sid, WinBuiltinAdministratorsSid) || IsWellKnownSid(sid, WinLocalSystemSid));
}
inline bool trustedInstaller(PSID sid)
{
    PSID raw{};
    if (!sid || !ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464", &raw)) return false;
    const std::unique_ptr<void, decltype(&LocalFree)> owned(raw, LocalFree);
    return EqualSid(sid, raw) != FALSE;
}
inline bool protectedHandle(HANDLE handle, bool directory, bool systemAncestor = false)
{
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory) return false;
    PSID owner{};
    PACL acl{};
    PSECURITY_DESCRIPTOR sd{};
    if (GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
        &owner, nullptr, &acl, nullptr, &sd) != ERROR_SUCCESS) return false;
    const std::unique_ptr<void, decltype(&LocalFree)> descriptor(sd, LocalFree);
    if ((!trustedSid(owner) && !(systemAncestor && trustedInstaller(owner))) || !acl || !IsValidAcl(acl)) return false;
    for (DWORD i = 0; i < acl->AceCount; ++i)
    {
        void* value{};
        if (!GetAce(acl, i, &value)) return false;
        const auto* ace = static_cast<ACCESS_ALLOWED_ACE*>(value);
        if ((ace->Header.AceFlags & INHERIT_ONLY_ACE) || ace->Header.AceType == ACCESS_DENIED_ACE_TYPE) continue;
        if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE) return false;
        auto* sid = const_cast<DWORD*>(&ace->SidStart);
        if (trustedSid(sid) || (systemAncestor && trustedInstaller(sid))) continue;
        DWORD unsafe = GENERIC_ALL | GENERIC_WRITE | WRITE_DAC | WRITE_OWNER | DELETE | FILE_DELETE_CHILD |
            FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA;
        if (!systemAncestor) unsafe |= FILE_WRITE_DATA | FILE_APPEND_DATA;
        if (ace->Mask & unsafe) return false;
    }
    return true;
}

inline bool protectedObject(const fs::path& path, bool directory = false, bool systemAncestor = false)
{
    const auto handle = CreateFileW(path.c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const std::unique_ptr<void, decltype(&CloseHandle)> object(handle, CloseHandle);
    return protectedHandle(handle, directory, systemAncestor);
}

inline fs::path bin()
{
    wchar_t programFiles[MAX_PATH]{};
    DWORD bytes = sizeof(programFiles);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion",
        L"ProgramFilesDir", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, programFiles, &bytes) != ERROR_SUCCESS)
        return {};
    const fs::path base(programFiles);
    if (!base.is_absolute() || base != base.lexically_normal() || GetDriveTypeW(base.root_path().c_str()) != DRIVE_FIXED) return {};
    for (auto ancestor = base;; ancestor = ancestor.parent_path())
    {
        if (!protectedObject(ancestor, true, true)) return {};
        if (ancestor == ancestor.root_path()) break;
    }
    const auto root = base / L"personalAPO-Dev";
    const auto path = root / L"bin";
    if (!protectedObject(root, true) || !protectedObject(path, true) || !protectedObject(root / L"personalAPO-dev.owner")) return {};
    return path;
}

// Check the packaged runtime before any elevation. The scoped selector repeats
// the same check before Qt initializes its platform plugins.
inline bool protectedSelector(const fs::path& executable)
{
    const auto directory = bin();
    if (directory.empty() || _wcsicmp((directory / L"DeviceSelector.exe").c_str(), executable.c_str())) return false;
    for (const auto* name : {L"DeviceSelector.exe", L"EqualizerAPO.dll", L"Qt6Core.dll", L"Qt6Gui.dll",
            L"Qt6Network.dll", L"Qt6Svg.dll", L"Qt6Widgets.dll", L"msvcp140.dll", L"msvcp140_1.dll",
            L"msvcp140_2.dll", L"vcruntime140.dll", L"vcruntime140_1.dll"})
        if (!protectedObject(directory / name)) return false;
    const auto qt = directory / L"qt";
    if (!protectedObject(qt, true)) return false;
    for (const auto* name : {L"platforms", L"styles", L"tls", L"iconengines", L"imageformats"})
        if (!protectedObject(qt / name, true)) return false;
    for (const auto* name : {L"platforms/qwindows.dll", L"styles/qmodernwindowsstyle.dll", L"tls/qschannelbackend.dll",
            L"iconengines/qsvgicon.dll", L"imageformats/qico.dll", L"imageformats/qsvg.dll"})
        if (!protectedObject(qt / name)) return false;
    return true;
}

inline bool recoveryUnblocked(const fs::path& directory)
{
    if (directory.empty()) return false;
    return GetFileAttributesW((directory / L"repair.blocked").c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetLastError() == ERROR_FILE_NOT_FOUND;
}

// A receipt alone never grants unattended access.
struct Receipt
{
    std::wstring sid;
    unsigned mask{};
    unsigned attempts{};
    unsigned long long last{};
    std::wstring endpoint, stable, container, parent, physical, hardware, interfaceId, unique, serial, history;
};
inline DeviceIdentity receiptIdentity(const Receipt& receipt, const std::wstring& guid)
{
    return {guid, receipt.stable, receipt.container, receipt.parent, receipt.physical,
        receipt.hardware, receipt.interfaceId, receipt.unique, receipt.serial};
}

inline bool sameScope(const Receipt& receipt, const Receipt& observed, const std::wstring& guid)
{
    return receipt.mask == observed.mask && receipt.endpoint == observed.endpoint && receipt.sid == observed.sid &&
        receipt.history.size() == 64 && receipt.history == observed.history &&
        matchIdentity(true, true, receiptIdentity(receipt, guid), receiptIdentity(observed, guid)) == IdentityMatch::exact;
}

inline bool bound(const Receipt& receipt, unsigned mask, const std::wstring& endpoint,
    const std::wstring& guid, const DeviceIdentity& live)
{
    return receipt.mask == mask && receipt.endpoint == endpoint && receipt.sid == recoveryUserSid() &&
        receipt.history.size() == 64 && historyDigest(guid) == receipt.history &&
        matchIdentity(true, true, receiptIdentity(receipt, guid), live) == IdentityMatch::exact;
}

inline unsigned long long utcSeconds()
{
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER value{};
    value.LowPart = now.dwLowDateTime;
    value.HighPart = now.dwHighDateTime;
    return value.QuadPart / 10000000;
}
inline bool available(const Receipt& receipt)
{
    const auto now = utcSeconds();
    return receipt.attempts < 2 && now >= receipt.last && now - receipt.last >= 30;
}
inline std::vector<std::wstring*> fields(Receipt& value)
{
    return {&value.sid, &value.endpoint, &value.stable, &value.container, &value.parent,
        &value.physical, &value.hardware, &value.interfaceId, &value.unique, &value.serial, &value.history};
}
inline fs::path receiptPath(const fs::path& directory, const std::wstring& guid, bool input)
{
    GUID parsed{};
    wchar_t canonical[39]{};
    if (directory.empty() || guid.size() != 38 || FAILED(IIDFromString(guid.c_str(), &parsed)) ||
        !StringFromGUID2(parsed, canonical, 39) || _wcsicmp(canonical, guid.c_str())) return {};
    return directory / ((input ? std::wstring(L"capture-") : std::wstring(L"render-")) + canonical + L".r1");
}
inline bool writeProtectedText(const fs::path& path, const std::wstring& text)
{
    if (path.empty() || text.empty() || text.size() > 32768) return false;
    GUID nonce{};
    wchar_t suffix[39]{};
    if (FAILED(CoCreateGuid(&nonce)) || !StringFromGUID2(nonce, suffix, 39)) return false;
    const auto temp = path.wstring() + suffix;
    PSECURITY_DESCRIPTOR sd{};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"O:BAD:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FR;;;BU)", SDDL_REVISION_1, &sd, nullptr)) return false;
    const std::unique_ptr<void, decltype(&LocalFree)> descriptor(sd, LocalFree);
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), sd, FALSE};
    const auto handle = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, &security, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    DWORD written{}, bytes = static_cast<DWORD>(text.size() * sizeof(wchar_t));
    const bool ok = WriteFile(handle, text.data(), bytes, &written, nullptr) && written == bytes && FlushFileBuffers(handle);
    CloseHandle(handle);
    if (ok && protectedObject(temp) && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temp.c_str());
    return false;
}
inline bool save(const fs::path& path, Receipt value)
{
    if (path.empty()) return false;
    std::wstring text = L"R1-v1\n" + std::to_wstring(value.mask) + L" " + std::to_wstring(value.attempts) +
        L" " + std::to_wstring(value.last) + L"\n";
    for (const auto* field : fields(value))
    {
        if (field->size() > 2048 || field->find_first_of(L"\r\n") != std::wstring::npos ||
            field->find(L'\0') != std::wstring::npos) return false;
        text += *field + L'\n';
    }
    return writeProtectedText(path, text);
}
inline bool decodeReceipt(const std::wstring& text, Receipt& value)
{
    if (text.empty() || text.size() > 65536 / sizeof(wchar_t) || text.find(L'\0') != std::wstring::npos)
        return false;
    std::wistringstream lines(text);
    std::wstring line;
    if (!std::getline(lines, line) || line != L"R1-v1" || !std::getline(lines, line)) return false;
    Receipt parsed;
    std::wistringstream numbers(line);
    if (!(numbers >> parsed.mask >> parsed.attempts >> parsed.last) || !numbers.eof() ||
        parsed.mask == 0 || parsed.mask >= 256 || parsed.attempts > 2 ||
        line != std::to_wstring(parsed.mask) + L" " + std::to_wstring(parsed.attempts) + L" " + std::to_wstring(parsed.last))
        return false;
    for (auto* field : fields(parsed))
        if (!std::getline(lines, *field) || field->size() > 2048 || field->find(L'\r') != std::wstring::npos) return false;
    if (std::getline(lines, line) || parsed.sid.empty() || parsed.endpoint.empty() ||
        parsed.history.size() != 64 || parsed.history.find_first_not_of(L"0123456789abcdef") != std::wstring::npos) return false;
    value = std::move(parsed);
    return true;
}
inline bool readProtectedText(const fs::path& path, std::wstring& text, BY_HANDLE_FILE_INFORMATION* info = nullptr)
{
    if (path.empty()) return false;
    const auto handle = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const std::unique_ptr<void, decltype(&CloseHandle)> file(handle, CloseHandle);
    if (!protectedHandle(handle, false)) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle, &size) || size.QuadPart <= 0 || size.QuadPart > 65536 || size.QuadPart % sizeof(wchar_t)) return false;
    if (info && !GetFileInformationByHandle(handle, info)) return false;
    text.assign(static_cast<size_t>(size.QuadPart) / sizeof(wchar_t), L'\0');
    DWORD read{};
    if (!ReadFile(handle, text.data(), static_cast<DWORD>(size.QuadPart), &read, nullptr) || read != size.QuadPart)
        return false;
    return true;
}
inline bool load(const fs::path& path, Receipt& value)
{
    std::wstring text;
    return readProtectedText(path, text) && decodeReceipt(text, value);
}
}
