#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <knownfolders.h>

#include "TargetSettings.h"
#include "SlotRepair.h"

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <utility>

namespace
{
constexpr wchar_t Header[] = L"personalAPO-targets-v3";
constexpr wchar_t PreviousHeader[] = L"personalAPO-targets-v2";
constexpr wchar_t LegacyHeader[] = L"personalAPO-targets-v1";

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
    constexpr size_t MaximumBytes = (TargetLimit * (EndpointIdLimit + 7) + 64) * sizeof(wchar_t);
    if (length <= 0 || length > static_cast<std::streamoff>(MaximumBytes) || length % static_cast<std::streamoff>(sizeof(wchar_t)) != 0)
        return false;
    std::wstring contents(static_cast<size_t>(length) / sizeof(wchar_t), L'\0');
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(contents.data()), static_cast<std::streamsize>(length))) return false;

    std::wistringstream lines(contents);
    std::wstring line;
    if (!std::getline(lines, line) || (line != Header && line != PreviousHeader && line != LegacyHeader)) return false;
    const bool legacy = line == LegacyHeader;
    bool enabled = false;
    if (line == Header)
    {
        if (!std::getline(lines, line) || (line != L"auto=0" && line != L"auto=1")) return false;
        enabled = line == L"auto=1";
    }
    std::vector<Target> read;
    while (std::getline(lines, line))
    {
        if (read.size() == TargetLimit || line.size() < 3 || line[1] != L'\t' ||
            (line[0] != L'I' && line[0] != L'O')) return false;
        Target target{line[0] == L'I' ? Direction::input : Direction::output, line.substr(2)};
        if (!legacy)
        {
            const auto split = target.id.rfind(L'\t');
            if (split == std::wstring::npos || split + 3 != target.id.size()) return false;
            for (size_t i = split + 1; i < target.id.size(); ++i)
            {
                if (target.id[i] < L'0' || target.id[i] > L'9') return false;
                target.observedSlots = target.observedSlots * 10 + static_cast<unsigned>(target.id[i] - L'0');
            }
            target.id.resize(split);
        }
        if (!validId(target.id) || std::find(read.begin(), read.end(), target) != read.end()) return false;
        read.push_back(std::move(target));
    }
    targets = std::move(read);
    autoEnabled_ = enabled;
    loaded_ = true;
    return true;
}

bool manager::TargetSettings::save(const std::vector<Target>& targets, bool autoEnabled) const
{
    if (!loaded_ || targets.size() > TargetLimit) return false;
    std::wstring data = std::wstring(Header) + (autoEnabled ? L"\nauto=1\n" : L"\nauto=0\n");
    for (const auto& target : targets)
    {
        if (!validId(target.id) || (target.observedSlots &&
            !knownMode(target.observedSlots, target.direction == Direction::input))) return false;
        data += (target.direction == Direction::input ? L"I\t" : L"O\t") + target.id + L'\t' +
            (target.observedSlots < 10 ? L"0" : L"") + std::to_wstring(target.observedSlots) + L'\n';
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
