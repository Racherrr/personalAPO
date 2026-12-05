#pragma once

namespace manager
{
constexpr int FxSlots[]{1, 2, 5, 6, 7, 13, 14, 15};

enum class SlotMode { unspecified, legacy, modern, captureSfxManual, unsupported };

constexpr SlotMode slotMode(unsigned mask, bool input)
{
    if (!mask) return SlotMode::unspecified;
    if (input)
        return mask == 1 ? SlotMode::legacy : mask == 4 ? SlotMode::captureSfxManual : SlotMode::unsupported;
    if (mask <= 3) return SlotMode::legacy;
    if (mask == 8 || mask == 12 || mask == 16 || mask == 20) return SlotMode::modern;
    return SlotMode::unsupported;
}

constexpr bool knownMode(unsigned mask, bool input)
{
    const auto mode = slotMode(mask, input);
    return mode == SlotMode::legacy || mode == SlotMode::modern;
}

enum class RepairResult : unsigned
{
    success, cancelled, busy, notSelected, inactive, prerequisites, unclearMode, conflictingSlot,
    rolledBack, rollbackFailed, invalidRequest, restartFailed, postRestartUnknown, planChanged
};

// The adapter compares the whole post-image before removing a committed addition.
template<class Adapter>
RepairResult repairSlots(Adapter& adapter, unsigned mask)
{
    if (!adapter.backup(mask)) return RepairResult::conflictingSlot;
    if (!adapter.write(mask) || !adapter.verify(mask) || !adapter.commit())
    {
        const bool aborted = adapter.rollback();
        return aborted && adapter.verifyBefore() ? RepairResult::rolledBack : RepairResult::rollbackFailed;
    }
    if (adapter.verifyCommitted(mask)) return RepairResult::success;
    return adapter.restoreCommitted(mask) && adapter.verifyBefore() ? RepairResult::rolledBack : RepairResult::rollbackFailed;
}
}
