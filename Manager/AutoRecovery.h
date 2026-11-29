#pragma once

#include "Recovery.h"
#include "SlotRepair.h"
#include <algorithm>
#include <iterator>

namespace manager
{
enum class AutoState { ready, running, previewed, completed, cooldown, paused, stopped };

// Keep one instance per Manager session. Only selected targets retain attempt history.
class AutoRecovery
{
public:
    void retain(const std::vector<Target>& targets)
    {
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& entry) {
            return std::find(targets.begin(), targets.end(), entry.target) == targets.end();
        }), entries_.end());
    }

    void healthy(const Target& target)
    {
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
            [&](const Entry& entry) { return entry.target == target; }), entries_.end());
    }

    void disconnected(const Target& target)
    {
        const auto it = find(target);
        if (it != entries_.end() && it->state == AutoState::previewed)
            entries_.erase(it);
    }

    AutoState begin(const Target& target, std::uint64_t now)
    {
        if (stopped_) return AutoState::stopped;
        if (active_) return AutoState::running;
        auto it = find(target);
        if (it == entries_.end())
        {
            if (entries_.size() >= TargetLimit) return AutoState::paused;
            entries_.push_back({target});
            it = std::prev(entries_.end());
        }
        if (it->state == AutoState::previewed || it->state == AutoState::completed ||
            it->state == AutoState::paused) return it->state;
        if (it->attempts && now - it->lastAttempt < 30000) return AutoState::cooldown;
        ++it->attempts;
        it->lastAttempt = now;
        active_ = target;
        return AutoState::ready;
    }

    void finish(RepairResult result, bool preview = false)
    {
        if (!active_) return;
        if (result == RepairResult::rollbackFailed) stopped_ = true;
        const auto it = find(*active_);
        if (it != entries_.end())
        {
            if (stopped_) it->state = AutoState::stopped;
            else if (result == RepairResult::success) it->state = preview ? AutoState::previewed : AutoState::completed;
            else it->state = it->attempts >= 2 ? AutoState::paused : AutoState::cooldown;
        }
        active_.reset();
    }

    bool stopped() const { return stopped_; }
    void stop() { stopped_ = true; }

private:
    struct Entry
    {
        Target target;
        unsigned attempts{};
        std::uint64_t lastAttempt{};
        AutoState state{AutoState::ready};
    };
    std::vector<Entry>::iterator find(const Target& target)
    {
        return std::find_if(entries_.begin(), entries_.end(), [&](const Entry& entry) { return entry.target == target; });
    }
    std::vector<Entry> entries_;
    std::optional<Target> active_;
    bool stopped_{};
};

}
