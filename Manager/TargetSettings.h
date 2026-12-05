#pragma once
#include "Recovery.h"
#include <filesystem>

namespace manager
{
class TargetSettings
{
public:
    static bool assignLogicalId(Target& target);
    bool load(std::vector<Target>& targets, bool migrate = true);
    bool loaded() const { return loaded_; }
    bool autoEnabled() const { return autoEnabled_; }
    bool save(const std::vector<Target>& targets, bool autoEnabled);

private:
    std::filesystem::path file_;
    std::wstring lastContents_;
    bool loaded_{};
    bool autoEnabled_{};
};
}
