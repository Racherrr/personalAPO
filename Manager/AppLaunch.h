#pragma once
#include <windows.h>
#include <filesystem>
#include <optional>
#include <string>

namespace manager
{
// Forward the build-tree entry point before acquiring the single-instance mutex.
inline std::optional<DWORD> launchPackage(const std::filesystem::path& module, bool background)
{
    const auto root = module.parent_path();
    if (_wcsicmp(root.filename().c_str(), L"Release") ||
        _wcsicmp(root.parent_path().filename().c_str(), L"x64")) return {};
    const auto app = root / L"personalAPO-app";
    const auto attributes = GetFileAttributesW(app.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return ERROR_BAD_PATHNAME;
    for (const auto name : {L"personalAPO.exe", L"PersonalApoUI.exe"})
    {
        const auto file = GetFileAttributesW((app / name).c_str());
        if (file == INVALID_FILE_ATTRIBUTES) return GetLastError();
        if (file & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return ERROR_BAD_PATHNAME;
    }
    const auto target = app / L"personalAPO.exe";
    std::wstring command = L"\"" + target.wstring() + L"\"";
    if (background) command += L" --background";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(target.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
            nullptr, app.c_str(), &startup, &child)) return GetLastError();
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    return ERROR_SUCCESS;
}
}
