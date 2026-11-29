#pragma once

#include "AudioStatus.h"
#include <deque>
#include <filesystem>

namespace manager
{
class UiSnapshot
{
public:
    ~UiSnapshot();
    void publish(const AudioStatus& status, const std::vector<Target>& targets,
        const std::wstring& details, const std::deque<std::wstring>& log);

private:
    std::filesystem::path path_;
    std::wstring last_;
};
}
