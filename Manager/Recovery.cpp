#include "Recovery.h"

namespace
{
constexpr unsigned ConfirmationDelayMs = 1000;
}

manager::Decision manager::assessRecovery(bool selected, Presence active, Registration registration, Presence slot, Presence config)
{
    if (!selected) return {DryRunState::excluded, NoFault};
    if (active == Presence::missing) return {DryRunState::disconnected, NoFault};
    if (active == Presence::unknown) return {DryRunState::unreadable, NoFault};
    if (registration == Registration::absent) return {DryRunState::notInstalled, NoFault};
    if (registration == Registration::partial) return {DryRunState::registrationPartial, NoFault};
    if (registration == Registration::unknown || slot == Presence::unknown || config == Presence::unknown)
        return {DryRunState::unreadable, NoFault};
    const unsigned faults = (slot == Presence::missing ? SlotMissing : NoFault) |
        (config == Presence::missing ? ConfigMissing : NoFault);
    return {faults ? DryRunState::recheck : DryRunState::registered, faults};
}

manager::Decision manager::RecoveryCheck::observe(Decision decision, std::uint64_t now)
{
    if (decision.state == DryRunState::recheck)
    {
        if (last_.state == DryRunState::candidate && last_.faults == decision.faults)
            return last_;
        if (!(last_ == decision)) started_ = now;
        if (now - started_ >= ConfirmationDelayMs) decision.state = DryRunState::candidate;
    }
    last_ = decision;
    return last_;
}

unsigned manager::RecoveryCheck::remainingMs(std::uint64_t now) const
{
    if (last_.state != DryRunState::recheck) return 0;
    const auto elapsed = now - started_;
    return elapsed >= ConfirmationDelayMs ? 1U : ConfirmationDelayMs - static_cast<unsigned>(elapsed);
}
