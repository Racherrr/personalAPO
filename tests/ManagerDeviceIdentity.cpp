#include "../Manager/DeviceIdentity.h"
#include <cassert>
using namespace manager;

int main()
{
    DeviceIdentity saved, live;
    saved.guid = live.guid = L"endpoint-A";
    assert(matchIdentity(true, true, saved, live) == IdentityMatch::exact); // optional properties absent
    saved.serial = L"known";
    rememberIdentity(saved, live);
    assert(saved.serial == L"known");
    assert(matchIdentity(false, true, saved, live) == IdentityMatch::conflict);
    live.guid.clear();
    assert(matchIdentity(true, true, saved, live) == IdentityMatch::unknown);
    live.guid = L"endpoint-B";
    assert(matchIdentity(true, true, saved, live) == IdentityMatch::conflict);
    saved.hardware = live.hardware = L"same-model";
    saved.interfaceId = live.interfaceId = L"same-interface";
    saved.unique = live.unique = L"1";
    assert(matchIdentity(true, false, saved, live) == IdentityMatch::unknown);
    saved.container = live.container = L"shared-container";
    assert(matchIdentity(true, false, saved, live) == IdentityMatch::unknown);
    saved.parent = live.parent = L"parent";
    assert(matchIdentity(true, false, saved, live) == IdentityMatch::hardwareCandidate);
    saved.stable = live.stable = L"stable";
    assert(matchIdentity(true, false, saved, live) == IdentityMatch::stableCandidate);
    live.physical = L"different";
    saved.physical = L"first";
    assert(matchIdentity(true, false, saved, live) == IdentityMatch::conflict);
    live.guid = saved.guid;
    assert(matchIdentity(true, true, saved, live) == IdentityMatch::conflict);
    MigrationCandidates candidates;
    candidates.observe(IdentityMatch::hardwareCandidate, false, L"first model");
    candidates.observe(IdentityMatch::hardwareCandidate, false, L"same model");
    assert(candidates.count == 2);
    candidates.observe(IdentityMatch::stableCandidate, false, L"stable");
    candidates.observe(IdentityMatch::hardwareCandidate, false, L"model");
    assert(candidates.count == 1 && candidates.name == L"stable");
    candidates.observe(IdentityMatch::stableCandidate, true, L"already mapped");
    assert(candidates.count == 2 && candidates.blocked);
}
