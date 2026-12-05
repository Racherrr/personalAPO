#include "../Manager/ReconstructionRules.h"
#include <cassert>

using namespace manager;

namespace
{
struct MockRegistry
{
    unsigned slots{4}, staged{};
    unsigned writes{}, deletes{};
    bool changed{}, failWrite{}, failCommit{}, failRollback{}, failReadback{}, failRestore{}, changedAfterCommit{};

    bool backup(unsigned expected) { return !changed && slots == 4 && expected == 20; }
    bool write(unsigned expected)
    {
        ++writes;
        staged = expected;
        return !failWrite;
    }
    bool verify(unsigned expected) const { return expected == staged; }
    bool commit()
    {
        if (failCommit) return false;
        slots = staged;
        changed = changedAfterCommit;
        return true;
    }
    bool rollback() { return !failRollback; }
    bool verifyBefore() const { return slots == 4 && !changed; }
    bool verifyCommitted(unsigned expected) const { return slots == expected && !changed && !failReadback; }
    bool restoreCommitted(unsigned expected)
    {
        if (changed || slots != expected || failRestore) return false;
        ++deletes;
        slots = 4;
        return true;
    }
};
}

int main()
{
    Target speaker{Direction::output, L"render", 20};
    speaker.intent = RegistrationIntent::registered;
    speaker.identity.guid = L"same-guid";
    const auto classify = [&](Presence binding, unsigned live, bool empty = false) {
        return classifyReconstruction(speaker, true, binding, live, empty);
    };
    assert(classify(Presence::found, 4) == ReconstructionCase::partialModernRender);
    assert(classify(Presence::found, 16) == ReconstructionCase::partialModernRender);
    assert(classify(Presence::found, 20) == ReconstructionCase::none);
    assert(classify(Presence::missing, 0, true) == ReconstructionCase::none); // R1 pattern
    assert(classify(Presence::missing, 0) == ReconstructionCase::manual); // foreign slot
    assert(classify(Presence::found, 12) == ReconstructionCase::manual);
    assert(classify(Presence::found, 0) == ReconstructionCase::manual); // ambiguous multi-APO
    assert(classify(Presence::unknown, 4) == ReconstructionCase::manual);
    assert(classifyReconstruction(speaker, false, Presence::found, 4, false) == ReconstructionCase::none);
    speaker.intent = RegistrationIntent::unregistered;
    assert(classify(Presence::found, 4) == ReconstructionCase::none);
    speaker.intent = RegistrationIntent::registered;
    speaker.direction = Direction::input;
    speaker.observedSlots = 4;
    assert(classify(Presence::found, 4) == ReconstructionCase::manual);
    assert(!knownMode(4, true));

    MockRegistry changed;
    changed.changed = true;
    assert(reconstructSlots(changed, 20) == RepairResult::conflictingSlot && !changed.writes);
    MockRegistry success;
    assert(reconstructSlots(success, 20) == RepairResult::success && success.slots == 20 && !success.deletes);
    MockRegistry partial;
    partial.failWrite = true;
    assert(reconstructSlots(partial, 20) == RepairResult::rolledBack && partial.slots == 4);
    MockRegistry commit;
    commit.failCommit = true;
    assert(reconstructSlots(commit, 20) == RepairResult::rolledBack && commit.slots == 4);
    MockRegistry rollback;
    rollback.failWrite = rollback.failRollback = true;
    assert(reconstructSlots(rollback, 20) == RepairResult::rollbackFailed);
    MockRegistry readback;
    readback.failReadback = true;
    assert(reconstructSlots(readback, 20) == RepairResult::rolledBack && readback.deletes == 1 && readback.slots == 4);
    MockRegistry external;
    external.changedAfterCommit = true;
    assert(reconstructSlots(external, 20) == RepairResult::rollbackFailed && !external.deletes && external.slots == 20);
    MockRegistry restore;
    restore.failReadback = restore.failRestore = true;
    assert(reconstructSlots(restore, 20) == RepairResult::rollbackFailed && !restore.deletes);
}
