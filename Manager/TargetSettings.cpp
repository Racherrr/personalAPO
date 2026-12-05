#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <knownfolders.h>

#include "TargetSettings.h"
#include "TargetFormat.h"

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <utility>

namespace
{
bool readContents(const std::filesystem::path& path, std::wstring& contents)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto length = static_cast<std::streamoff>(file.tellg());
    constexpr size_t MaximumBytes = manager::targetFormat::MaxChars * sizeof(wchar_t);
    if (length <= 0 || length > static_cast<std::streamoff>(MaximumBytes) || length % static_cast<std::streamoff>(sizeof(wchar_t)) != 0)
        return false;
    contents.assign(static_cast<size_t>(length) / sizeof(wchar_t), L'\0');
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(contents.data()), static_cast<std::streamsize>(length))) return false;

    return true;
}
}

bool manager::TargetSettings::load(std::vector<Target>& targets, bool migrate)
{
    PWSTR raw{};
    const HRESULT result = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> directory(raw, CoTaskMemFree);
    if (FAILED(result) || !directory) return false;
    file_ = std::filesystem::path(directory.get()) / L"personalAPO" / L"Manager" / L"targets.txt";

    const DWORD attributes = GetFileAttributesW(file_.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        loaded_ = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
        return loaded_;
    }
    std::wstring contents;
    if (!readContents(file_, contents)) return false;

    std::vector<Target> read;
    bool enabled{}, current{};
    if (!targetFormat::decode(contents, read, enabled, current)) return false;
    if (!current)
        for (auto& target : read)
            if (!assignLogicalId(target)) return false;
    lastContents_ = std::move(contents);
    targets = std::move(read);
    autoEnabled_ = enabled;
    loaded_ = true;
    if (!current && migrate && !save(targets, false)) { loaded_ = false; return false; }
    return true;
}

bool manager::TargetSettings::assignLogicalId(Target& target)
{
    GUID guid{};
    wchar_t text[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, text, 39)) return false;
    target.logicalId = text;
    return true;
}

bool manager::TargetSettings::save(const std::vector<Target>& targets, bool autoEnabled)
{
    if (!loaded_ || targets.size() > TargetLimit) return false;
    std::wstring data;
    if (!targetFormat::encode(targets, autoEnabled, data)) return false;
    std::error_code error;
    std::filesystem::create_directories(file_.parent_path(), error);
    if (error) return false;
    const auto lockPath = file_.wstring() + L".lock";
    const auto raw = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) return false;
    const std::unique_ptr<void, decltype(&CloseHandle)> guard(raw, CloseHandle);
    // Another login session can own a Manager for the same profile.
    if (GetFileAttributesW(file_.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        if (GetLastError() != ERROR_FILE_NOT_FOUND || !lastContents_.empty()) return false;
    }
    else
    {
        std::wstring current;
        if (!readContents(file_, current) || current != lastContents_) return false;
    }
    GUID guid{};
    wchar_t suffix[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, suffix, 39)) return false;
    const auto temporary = file_.wstring() + suffix;
    const auto handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const DWORD bytes = static_cast<DWORD>(data.size() * sizeof(wchar_t));
    DWORD written{};
    const bool saved = WriteFile(handle, data.data(), bytes, &written, nullptr) && written == bytes && FlushFileBuffers(handle);
    CloseHandle(handle);
    if (saved && MoveFileExW(temporary.c_str(), file_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        lastContents_ = std::move(data);
        return true;
    }
    DeleteFileW(temporary.c_str());
    return false;
}
