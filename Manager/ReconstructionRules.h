#pragma once
#include "Recovery.h"
#include "SlotRepair.h"

namespace manager
{
enum class ReconstructionCase { none, partialModernRender, manual };

constexpr bool reconstructableMode(Direction direction, unsigned mask)
{
    return direction == Direction::output && (mask == 12 || mask == 20);
}

inline ReconstructionCase classifyReconstruction(const Target& target, bool sameActiveIdentity,
    Presence binding, unsigned observed, bool emptyFx)
{
    if (!target.selected() || target.intent != RegistrationIntent::registered || !sameActiveIdentity ||
        target.identity.guid.empty()) return ReconstructionCase::none;
    if (binding == Presence::missing && emptyFx && knownMode(target.observedSlots, target.direction == Direction::input)) return ReconstructionCase::none; // R1 shape
    if (binding == Presence::found && observed == target.observedSlots && observed &&
        knownMode(observed, target.direction == Direction::input)) return ReconstructionCase::none;
    if (reconstructableMode(target.direction, target.observedSlots) &&
        binding == Presence::found && observed && observed != target.observedSlots &&
        (observed & target.observedSlots) == observed) return ReconstructionCase::partialModernRender;
    return ReconstructionCase::manual;
}

// A committed rollback must compare the entire post-image before deleting our addition.
template<class Adapter>
RepairResult reconstructSlots(Adapter& adapter, unsigned expected)
{
    if (!adapter.backup(expected)) return RepairResult::conflictingSlot;
    if (!adapter.write(expected) || !adapter.verify(expected) || !adapter.commit())
    {
        const bool aborted = adapter.rollback();
        return aborted && adapter.verifyBefore() ? RepairResult::rolledBack : RepairResult::rollbackFailed;
    }
    if (adapter.verifyCommitted(expected)) return RepairResult::success;
    return adapter.restoreCommitted(expected) && adapter.verifyBefore() ?
        RepairResult::rolledBack : RepairResult::rollbackFailed;
}
}
