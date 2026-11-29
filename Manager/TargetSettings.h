#pragma once
#include "Recovery.h"
#include <filesystem>

namespace manager
{
class TargetSettings
{
public:
    bool load(std::vector<Target>& targets);
    bool loaded() const { return loaded_; }
    bool autoEnabled() const { return autoEnabled_; }
    bool save(const std::vector<Target>& targets, bool autoEnabled) const;

private:
    std::filesystem::path file_;
    bool loaded_{};
    bool autoEnabled_{};
};
}
