#pragma once

namespace manager
{
constexpr int FxSlots[]{1, 2, 5, 6, 7, 13, 14, 15};

constexpr bool knownMode(unsigned mask, bool input)
{
    return input ? mask == 1 : mask == 1 || mask == 2 || mask == 3 ||
        mask == 8 || mask == 12 || mask == 16 || mask == 20;
}

enum class RepairResult : unsigned
{
    success, cancelled, busy, notSelected, inactive, prerequisites, unclearMode, conflictingSlot,
    rolledBack, rollbackFailed, invalidRequest, restartFailed, postRestartUnknown
};

// Adapter owns the backup and the transaction. Only the supplied slot mask may be changed.
template<class Adapter>
RepairResult repairSlots(Adapter& adapter, unsigned mask)
{
    if (!adapter.backup(mask)) return RepairResult::conflictingSlot;
    if (!adapter.write(mask) || !adapter.verify(mask) || !adapter.commit())
        return adapter.rollback() ? RepairResult::rolledBack : RepairResult::rollbackFailed;
    if (adapter.verifyCommitted(mask)) return RepairResult::success;
    return adapter.restoreCommitted(mask) ? RepairResult::rolledBack : RepairResult::rollbackFailed;
}
}
