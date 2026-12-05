#include "../Manager/SlotRepair.h"

#include <cstdlib>
#include <initializer_list>

using manager::RepairResult;

namespace
{
void require(bool condition)
{
    if (!condition) std::abort();
}

struct MockRegistry
{
    unsigned live{}, staged{}, writes{};
    bool failWrite{}, failVerify{}, failCommit{}, failRollback{}, failPostCheck{}, failRestore{}, failBeforeCheck{};

    bool backup(unsigned) { return live == 0; }
    bool write(unsigned mask)
    {
        ++writes;
        staged = failWrite ? mask & 1U : mask;
        return !failWrite;
    }
    bool verify(unsigned mask) const { return staged == mask && !failVerify; }
    bool commit()
    {
        if (failCommit) return false;
        live = staged;
        return true;
    }
    bool rollback()
    {
        if (failRollback) return false;
        staged = live;
        return true;
    }
    bool verifyBefore() const { return live == 0 && !failBeforeCheck; }
    bool verifyCommitted(unsigned mask) const { return live == mask && !failPostCheck; }
    bool restoreCommitted(unsigned mask)
    {
        if (failRestore || live != mask) return false;
        live = 0;
        return true;
    }
};
}

int main()
{
    using manager::knownMode;
    using manager::repairSlots;
    static_assert(knownMode(1, true) && knownMode(12, false) && knownMode(20, false));
    static_assert(!knownMode(4, true) && !knownMode(4, false) && !knownMode(128, false));
    using manager::slotMode;
    using manager::SlotMode;
    static_assert(slotMode(4, true) == SlotMode::captureSfxManual);
    static_assert(slotMode(20, true) == SlotMode::unsupported && slotMode(0, true) == SlotMode::unspecified);
    static_assert(slotMode(20, false) == SlotMode::modern);
    for (unsigned mask = 0; mask < 32; ++mask)
        require(knownMode(mask, false) == (mask == 1 || mask == 2 || mask == 3 ||
            mask == 8 || mask == 12 || mask == 16 || mask == 20));
    MockRegistry success;
    require(repairSlots(success, 3) == RepairResult::success && success.live == 3);

    MockRegistry conflict;
    conflict.live = 8;
    require(repairSlots(conflict, 3) == RepairResult::conflictingSlot && !conflict.writes && conflict.live == 8);

    for (auto fault : {&MockRegistry::failWrite, &MockRegistry::failVerify, &MockRegistry::failCommit,
            &MockRegistry::failPostCheck})
    {
        MockRegistry mock;
        mock.*fault = true;
        require(repairSlots(mock, 3) == RepairResult::rolledBack && mock.live == 0);
    }

    MockRegistry failedRollback;
    failedRollback.failWrite = failedRollback.failRollback = true;
    require(repairSlots(failedRollback, 3) == RepairResult::rollbackFailed);

    for (auto fault : {&MockRegistry::failWrite, &MockRegistry::failPostCheck})
    {
        MockRegistry mock;
        mock.*fault = mock.failBeforeCheck = true;
        require(repairSlots(mock, 3) == RepairResult::rollbackFailed);
    }

    MockRegistry failedRestore;
    failedRestore.failPostCheck = failedRestore.failRestore = true;
    require(repairSlots(failedRestore, 3) == RepairResult::rollbackFailed && failedRestore.live == 3);
}
