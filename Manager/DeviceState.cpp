#include "DeviceState.h"

#include <algorithm>
#include <utility>

std::vector<manager::EndpointChange> manager::DeviceTracker::update(const EndpointList& current)
{
    std::vector<EndpointChange> changes;
    if (!current.complete) return changes;

    std::unordered_map<std::wstring, Endpoint> next;
    for (const auto& endpoint : current.active)
    {
        next.emplace(endpoint.id, endpoint);
        if (!initialized_) continue;
        const auto previous = active_.find(endpoint.id);
        if (previous == active_.end())
        {
            const auto inactive = std::find(recentInactive_.begin(), recentInactive_.end(), endpoint.id);
            const bool reactivated = inactive != recentInactive_.end();
            if (reactivated) recentInactive_.erase(inactive);
            changes.push_back({reactivated ? ChangeKind::reactivated : ChangeKind::added, endpoint.id, endpoint.name});
        }
        else if (previous->second.name != endpoint.name || previous->second.apoBinding != endpoint.apoBinding ||
            previous->second.observedSlots != endpoint.observedSlots || previous->second.guid != endpoint.guid)
            changes.push_back({ChangeKind::updated, endpoint.id, endpoint.name});
    }

    constexpr size_t HistoryLimit = 32;
    for (const auto& [id, endpoint] : active_)
    {
        if (next.find(id) != next.end()) continue;
        changes.push_back({ChangeKind::removed, id, endpoint.name});
        if (recentInactive_.size() == HistoryLimit) recentInactive_.pop_front();
        recentInactive_.push_back(id);
    }

    if (current.defaultId)
    {
        if (initialized_ && defaultId_ && *defaultId_ != *current.defaultId)
        {
            const auto endpoint = next.find(*current.defaultId);
            changes.push_back({ChangeKind::defaultChanged, *current.defaultId,
                endpoint != next.end() ? endpoint->second.name : L""});
        }
        defaultId_ = current.defaultId;
    }
    initialized_ = true;
    active_ = std::move(next);
    return changes;
}
