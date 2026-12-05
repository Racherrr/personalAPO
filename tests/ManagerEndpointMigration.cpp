#include "../Manager/EndpointMigration.h"
#include <cassert>

using namespace manager;

int main()
{
    constexpr auto token = "{00000000-0000-0000-0000-000000000001}";
    constexpr auto otherToken = "{00000000-0000-0000-0000-000000000002}";
    const auto header = migrationJournalHeader(token);
    assert(migrationJournalMatches(header + "{}", token));
    assert(!migrationJournalMatches(header, otherToken));
    assert(!migrationJournalMatches(header.substr(0, header.size() - 1), token));
    assert(!migrationJournalMatches(header + "{}", "short"));
    assert(!migrationJournalMatches("{\"version\":1}", token));
    Target oldDevice{Direction::output, L"old", 20};
    oldDevice.logicalId = L"logical";
    oldDevice.intent = RegistrationIntent::registered;
    oldDevice.identity.guid = L"old-guid";
    oldDevice.identity.stable = L"stable";
    oldDevice.identity.physical = L"physical";
    oldDevice.identity.container = L"container";
    oldDevice.identity.hardware = L"model";

    auto replacement = oldDevice.identity;
    replacement.guid = L"new-guid";
    assert(migrationEvidence(oldDevice, L"new", replacement));
    assert(migrationEvidence(oldDevice, L"old", replacement)); // GUID changed with same endpoint ID
    assert(!migrationEvidence(oldDevice, L"old", oldDevice.identity));
    auto identicalModel = replacement;
    identicalModel.stable.clear();
    identicalModel.physical = L"another instance";
    assert(!migrationEvidence(oldDevice, L"new", identicalModel)); // a model or container alone is insufficient
    replacement.stable.clear();
    assert(migrationEvidence(oldDevice, L"new", replacement)); // confirmed container and physical ancestry
    replacement.container = L"conflicting";
    assert(!migrationEvidence(oldDevice, L"new", replacement));
    replacement = oldDevice.identity;
    replacement.guid = L"new-guid";
    oldDevice.intent = RegistrationIntent::unregistered;
    assert(!migrationEvidence(oldDevice, L"new", replacement));
    oldDevice.intent = RegistrationIntent::registered;
    oldDevice.transaction = L"pending";
    assert(!migrationEvidence(oldDevice, L"new", replacement));
    oldDevice.transaction.clear();

    Target other{Direction::input, L"claimed", 1};
    other.logicalId = L"other logical";
    other.identity.guid = L"NEW-GUID";
    const std::vector<Target> targets{oldDevice, other};
    assert(mappedElsewhere(targets, oldDevice, L"claimed", L"other guid"));
    assert(mappedElsewhere(targets, oldDevice, L"new", replacement.guid));
    assert(!mappedElsewhere({oldDevice}, oldDevice, L"new", replacement.guid));
    assert(considerMigration(false, false) == MigrationChoice::unique);
    assert(considerMigration(true, false) == MigrationChoice::ambiguous); // a second apparent replacement
    assert(considerMigration(false, true) == MigrationChoice::ambiguous);
    assert(recoveryRoute(false, false, false, false) == RecoveryRoute::none);
    assert(recoveryRoute(false, false, false, true) == RecoveryRoute::slotRepair);
    assert(recoveryRoute(false, true, false, true) == RecoveryRoute::reconstruction);
    assert(recoveryRoute(true, true, false, true) == RecoveryRoute::migration);
    assert(recoveryRoute(false, false, true, true) == RecoveryRoute::manual);
}
