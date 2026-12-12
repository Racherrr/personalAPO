#pragma once
#include "TargetFormat.h"
#include "SlotRepair.h"
#include "BootBenchmark.h"
#include <set>

namespace manager::boot
{
inline constexpr wchar_t Service[] = L"PersonalApoBootRecovery";
inline constexpr wchar_t Policy[] = L"boot-r1.v1";
inline constexpr wchar_t Metrics[] = L"boot-benchmark.csv";
inline constexpr unsigned long long WindowMs = 120000;
inline constexpr size_t MaxDevices = 16;
enum EnrollmentError : int
{
    noTargets = 20001, runtimeMissing, busyState, unavailable, mismatch, invalidReceipt, conflictingFx, invalidPolicy
};

inline bool inWindow(unsigned long long uptime, bool sessionKnown, bool signedIn)
{
    return uptime < WindowMs && sessionKnown && !signedIn;
}

// Legacy approval mode can only offer one initial candidate, never a later hotplug.
struct StartupOffer
{
    unsigned long long deadline{};
    std::set<std::wstring> initial;
    bool collecting{};
    void begin(unsigned long long now)
    {
        collecting = true;
        deadline = now + 5000;
    }
    bool allows(const std::wstring& id, unsigned long long now) const
    {
        return deadline && now < deadline && now < WindowMs && initial.count(id);
    }
    void close() { deadline = 0; collecting = false; initial.clear(); }
};

inline bool selectable(const Target& target)
{
    return target.direction == Direction::output && target.intent == RegistrationIntent::registered &&
        target.transaction.empty() && knownMode(target.observedSlots, false) && targetFormat::validGuid(target.identity.guid);
}

struct Grant
{
    std::wstring guid, receipt, fx;
    std::wstring line() const { return guid + L" " + receipt + L" " + fx + L"\n"; }
};

inline bool digest(const std::wstring& text)
{
    return text.size() == 64 && text.find_first_not_of(L"0123456789abcdef") == std::wstring::npos;
}

inline bool parse(const std::wstring& text, std::vector<Grant>& grants)
{
    grants.clear();
    if (text.empty() || text.back() != L'\n') return false;
    std::wistringstream stream(text);
    std::set<std::wstring> seen;
    std::wstring line;
    std::vector<Grant> next;
    while (std::getline(stream, line))
    {
        Grant grant;
        std::wistringstream fields(line);
        if (!(fields >> grant.guid >> grant.receipt >> grant.fx) || grant.line() != line + L"\n" ||
            !targetFormat::validGuid(grant.guid) || grant.guid.find_first_of(L"abcdef") != std::wstring::npos ||
            !digest(grant.receipt) || !digest(grant.fx) || !seen.insert(grant.guid).second ||
            next.size() >= MaxDevices) return false;
        next.push_back(grant);
    }
    grants.swap(next);
    return !grants.empty();
}

// The caller holds the lifecycle lock until the entire batch has been verified or reversed.
template<class Batch>
Outcome applyBatch(Batch& batch, Sample& stats)
{
    if (!stats.candidates || stats.candidates > MaxDevices || stats.committed || stats.restarts)
        return Outcome::skipped;
    if (!batch.reserve()) return Outcome::blocked;
    const auto rollback = [&] {
        for (unsigned i = stats.committed; i > 0; --i)
            if (!batch.reverse(i - 1)) return Outcome::uncertain;
        return batch.release() ? Outcome::rolledBack : Outcome::uncertain;
    };
    for (unsigned i = 0; i < stats.candidates; ++i)
    {
        if (!batch.allowed()) return rollback();
        const auto result = batch.write(i);
        if (result == RepairResult::rollbackFailed) return Outcome::uncertain;
        if (result != RepairResult::success) return rollback();
        ++stats.committed;
    }
    if (!batch.allowed()) return rollback();
    ++stats.restarts;
    if (!batch.restart(stats)) return Outcome::restartFailed;
    for (unsigned i = 0; i < stats.candidates; ++i)
        if (!batch.verify(i)) return Outcome::verificationFailed;
    return batch.release() ? Outcome::restored : Outcome::uncertain;
}

enum class Decision { skip, healthy, repair };
inline Decision decide(bool unique, bool approved, Presence binding, bool empty, unsigned observed, unsigned mask)
{
    if (!unique || !approved || !knownMode(mask, false)) return Decision::skip;
    if (binding == Presence::found && observed == mask && !empty) return Decision::healthy;
    return binding == Presence::missing && !observed && empty ? Decision::repair : Decision::skip;
}
}
