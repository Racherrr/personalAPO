#pragma once
#include "AudioStatus.h"
#include "ReconstructionRules.h"
#include "RecoveryAuthorization.h"

namespace manager
{
struct ReconstructionPlan
{
    unsigned expected{}, present{};
    std::wstring guid, fx, history, summary;
    bool pinnedBoot{};
    unsigned addition() const { return expected & ~present; }
    std::wstring token() const;
    bool matches(HKEY fxKey, HKEY historyKey, unsigned mask) const;
};

std::optional<ReconstructionPlan> planSlotRepair(const Target& target, const authorization::Receipt& receipt);

// Called by the ordinary Manager before elevation and independently by the Helper.
std::optional<ReconstructionPlan> planReconstruction(IMMDeviceEnumerator* enumerator, const Target& target,
    const authorization::Receipt& receipt, std::wstring& reason);
}
