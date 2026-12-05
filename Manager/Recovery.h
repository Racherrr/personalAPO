#pragma once

#include "DeviceState.h"

#include <cstdint>

namespace manager
{
enum class Direction { output, input };
enum class RegistrationIntent { legacy, pending, registered, unregistered };
struct Target
{
    Direction direction;
    std::wstring id;
    unsigned observedSlots{};
    std::wstring logicalId{};
    RegistrationIntent intent{RegistrationIntent::legacy};
    DeviceIdentity identity{};
    std::wstring transaction{};
    bool pendingRegistration() const { return intent == RegistrationIntent::pending ||
        (!transaction.empty() && transaction != L"offered"); }
    bool selected() const { return !pendingRegistration() &&
        (intent == RegistrationIntent::registered || intent == RegistrationIntent::legacy); }
    bool canOfferApproval() const { return intent == RegistrationIntent::registered && transaction.empty(); }
    bool operator==(const Target& other) const { return direction == other.direction && id == other.id; }
};
constexpr size_t TargetLimit = 64;
constexpr size_t EndpointIdLimit = 2048;

enum class Registration { absent, present, partial, unknown };
enum class DryRunState { excluded, disconnected, notInstalled, registrationPartial, unreadable, registered, recheck, candidate };
enum Fault : unsigned { NoFault = 0, SlotMissing = 1, ConfigMissing = 2 };
struct Decision
{
    DryRunState state;
    unsigned faults;
    bool operator==(const Decision& other) const { return state == other.state && faults == other.faults; }
};

Decision assessRecovery(bool selected, Presence active, Registration registration, Presence slot, Presence config);

class RecoveryCheck
{
public:
    Decision observe(Decision decision, std::uint64_t now);
    unsigned remainingMs(std::uint64_t now) const;

private:
    Decision last_{DryRunState::excluded, NoFault};
    std::uint64_t started_{};
};
}
