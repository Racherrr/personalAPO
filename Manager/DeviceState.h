#pragma once

#include "DeviceIdentity.h"
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace manager
{
enum class Presence { found, missing, unknown };

struct Endpoint
{
    std::wstring id;
    std::wstring name;
    Presence apoBinding;
    unsigned observedSlots{};
    bool emptyFxSlots{};
    std::wstring guid{};
    std::optional<DeviceIdentity> identity;
};

struct EndpointList
{
    bool complete{};
    // nullopt is an unknown default. An empty ID is a confirmed absence.
    std::optional<std::wstring> defaultId;
    std::vector<Endpoint> active;
};

enum class ChangeKind { added, reactivated, removed, updated, defaultChanged };

struct EndpointChange
{
    ChangeKind kind;
    std::wstring id;
    std::wstring name;
};

class DeviceTracker
{
public:
    std::vector<EndpointChange> update(const EndpointList& current);

private:
    bool initialized_{};
    std::unordered_map<std::wstring, Endpoint> active_;
    std::optional<std::wstring> defaultId_;
    std::deque<std::wstring> recentInactive_;
};
}
