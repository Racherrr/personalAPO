#include "UiSnapshot.h"

#include <objbase.h>
#include <shlobj.h>
#include <algorithm>
#include <fstream>
#include <memory>

namespace
{
std::wstring field(std::wstring value)
{
    for (auto& ch : value)
        if (ch == L'\n' || ch == L'\r' || ch == L'\t') ch = L' ';
    return value;
}
}

manager::UiSnapshot::~UiSnapshot()
{
    if (!path_.empty()) DeleteFileW(path_.c_str());
}

void manager::UiSnapshot::publish(const AudioStatus& status, const std::vector<Target>& targets,
    const std::wstring& details, const std::deque<std::wstring>& log, const MigrationTicket* migration)
{
    if (path_.empty())
    {
        DWORD session{};
        PWSTR raw{};
        if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
            FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &raw))) return;
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> local(raw, CoTaskMemFree);
        const auto dir = std::filesystem::path(local.get()) / L"personalAPO" / L"Manager";
        std::error_code error;
        std::filesystem::create_directories(dir, error);
        if (error) return;
        path_ = dir / (L"status-" + std::to_wstring(session) + L".txt");
    }

    std::wstring contents = L"personalAPO-status-v2\n";
    contents += status.registration == Registration::present ? L"R\t1\n" : L"R\t0\n";
    const auto append = [&](const EndpointList& endpoints, Direction direction)
    {
        if (!endpoints.complete) return;
        for (const auto& endpoint : endpoints.active)
        {
            const auto target = std::find(targets.begin(), targets.end(), Target{direction, endpoint.id});
            const bool selected = target != targets.end() && target->selected();
            const wchar_t* binding = endpoint.apoBinding == Presence::found ? L"연결 확인" :
                (endpoint.apoBinding == Presence::missing ? L"연결 없음" : L"조회 불가");
            contents += (direction == Direction::output ? L"D\tO\t" : L"D\tI\t") + field(endpoint.id) +
                L"\t" + field(endpoint.name.empty() ? L"이름 미확인" : endpoint.name) + L"\t" + binding +
                (endpoints.defaultId && *endpoints.defaultId == endpoint.id ? L"\t1" : L"\t0") +
                (selected ? L"\t1\t" : L"\t0\t") + field(endpoint.guid) + L"\n";
        }
    };
    append(status.outputs, Direction::output);
    append(status.inputs, Direction::input);
    if (migration)
    {
        contents += std::wstring(L"M\t") + (migration->direction == Direction::input ? L"I\t" : L"O\t") +
            migration->token + L"\t" + migration->logicalId + L"\t" + field(migration->oldId) + L"\t" +
            migration->oldGuid + L"\t" + field(migration->newId) + L"\t" + migration->newGuid +
            L"\t" + field(migration->name) + L"\n";
    }
    const auto addStatus = [&](const std::wstring& line) { contents += L"S\t" + field(line) + L"\n"; };
    size_t start = 0;
    while (start < details.size())
    {
        const auto end = details.find(L'\n', start);
        addStatus(details.substr(start, end == std::wstring::npos ? end : end - start));
        if (end == std::wstring::npos) break;
        start = end + 1;
    }
    addStatus(L"최근 이벤트");
    for (const auto& line : log) addStatus(line);
    if (contents == last_ || contents.size() > 512 * 1024) return;

    auto temporary = path_;
    temporary += L".tmp";
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(contents.data()), static_cast<std::streamsize>(contents.size() * sizeof(wchar_t)));
    file.close();
    if (file && MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING))
        last_ = std::move(contents);
    else
        DeleteFileW(temporary.c_str());
}
