#pragma once
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <filesystem>
#include <memory>
#include "EndpointMigration.h"

namespace manager
{
inline std::filesystem::path migrationJournalPath()
{
    PWSTR raw{};
    const auto result = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> directory(raw, CoTaskMemFree);
    if (FAILED(result) || !directory) return {};
    return std::filesystem::path(directory.get()) / L"personalAPO" / MigrationJournalName;
}

inline bool migrationPending()
{
    const auto path = migrationJournalPath();
    if (path.empty()) return true;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    const auto error = GetLastError();
    return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
}

using MigrationJournalHandle = std::unique_ptr<void, decltype(&CloseHandle)>;

inline MigrationJournalHandle openMigrationJournal(const std::wstring& token)
{
    const auto path = migrationJournalPath();
    if (path.empty() || token.size() != 38) return {nullptr, CloseHandle};
    const auto raw = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (raw == INVALID_HANDLE_VALUE) return {nullptr, CloseHandle};
    MigrationJournalHandle file(raw, CloseHandle);
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    char header[MigrationJournalPrefix.size() + 39]{};
    DWORD bytes{};
    const bool valid = GetFileInformationByHandle(file.get(), &info) &&
        !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
        GetFileSizeEx(file.get(), &size) && size.QuadPart > static_cast<LONGLONG>(sizeof(header)) &&
        size.QuadPart <= static_cast<LONGLONG>(MigrationJournalLimit) &&
        ReadFile(file.get(), header, sizeof(header), &bytes, nullptr) && bytes == sizeof(header) &&
        migrationJournalMatches(std::string_view(header, bytes), std::string(token.begin(), token.end()));
    if (!valid) file.reset();
    return file;
}
}
