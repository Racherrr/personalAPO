#pragma once
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <memory>
#include "EndpointMigration.h"

namespace manager
{
inline bool migrationPending()
{
    PWSTR raw{};
    const auto result = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> directory(raw, CoTaskMemFree);
    if (FAILED(result) || !directory) return true;
    const auto path = std::filesystem::path(directory.get()) / L"personalAPO" / MigrationJournalName;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    const auto error = GetLastError();
    return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
}
}
