#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <knownfolders.h>

#include "TargetSettings.h"

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <utility>

namespace
{
constexpr wchar_t Header[] = L"personalAPO-targets-v1";

bool validId(const std::wstring& id)
{
    return !id.empty() && id.size() <= manager::EndpointIdLimit &&
        id.find_first_of(L"\t\r\n") == std::wstring::npos && id.find(L'\0') == std::wstring::npos;
}
}

bool manager::TargetSettings::load(std::vector<Target>& targets)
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
    std::ifstream file(file_, std::ios::binary | std::ios::ate);
    const auto length = static_cast<std::streamoff>(file.tellg());
    constexpr size_t MaximumBytes = (TargetLimit * (EndpointIdLimit + 3) + 64) * sizeof(wchar_t);
    if (length <= 0 || length > static_cast<std::streamoff>(MaximumBytes) || length % static_cast<std::streamoff>(sizeof(wchar_t)) != 0)
        return false;
    std::wstring contents(static_cast<size_t>(length) / sizeof(wchar_t), L'\0');
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(contents.data()), static_cast<std::streamsize>(length))) return false;

    std::wistringstream lines(contents);
    std::wstring line;
    if (!std::getline(lines, line) || line != Header) return false;
    std::vector<Target> read;
    while (std::getline(lines, line))
    {
        if (read.size() == TargetLimit || line.size() < 3 || line[1] != L'\t' ||
            (line[0] != L'I' && line[0] != L'O')) return false;
        Target target{line[0] == L'I' ? Direction::input : Direction::output, line.substr(2)};
        if (!validId(target.id) || std::find(read.begin(), read.end(), target) != read.end()) return false;
        read.push_back(std::move(target));
    }
    targets = std::move(read);
    loaded_ = true;
    return true;
}

bool manager::TargetSettings::save(const std::vector<Target>& targets) const
{
    if (!loaded_ || targets.size() > TargetLimit) return false;
    std::wstring data = std::wstring(Header) + L'\n';
    for (const auto& target : targets)
    {
        if (!validId(target.id)) return false;
        data += (target.direction == Direction::input ? L"I\t" : L"O\t") + target.id + L'\n';
    }
    std::error_code error;
    std::filesystem::create_directories(file_.parent_path(), error);
    if (error) return false;
    const auto temporary = file_.wstring() + L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    std::ofstream output(std::filesystem::path(temporary), std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(wchar_t)));
    output.close();
    if (output && MoveFileExW(temporary.c_str(), file_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temporary.c_str());
    return false;
}
