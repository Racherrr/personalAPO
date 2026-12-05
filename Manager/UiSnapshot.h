#pragma once

#include "AudioStatus.h"
#include "EndpointMigration.h"
#include <deque>
#include <filesystem>

namespace manager
{
class UiSnapshot
{
public:
    ~UiSnapshot();
    void publish(const AudioStatus& status, const std::vector<Target>& targets,
        const std::wstring& details, const std::deque<std::wstring>& log, const MigrationTicket* migration);

private:
    std::filesystem::path path_;
    std::wstring last_;
};
}
