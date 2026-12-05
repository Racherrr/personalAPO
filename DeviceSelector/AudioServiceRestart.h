#pragma once

#include <algorithm>
#include <string>
#include <vector>

namespace activation
{
enum class ServiceState { running, stopped, paused, pending };

struct RestartResult
{
    std::wstring error;
    std::vector<std::wstring> unrestored;
};

// The controller owns handles and shares a deadline within each phase.
// Enumeration is completed before any service is stopped.
template<class Controller>
RestartResult restartAudio(Controller& control)
{
    const std::wstring root = L"AudioSrv";
    std::vector<std::wstring> plan, visiting, touched;
    constexpr std::size_t limit = 64;
    control.beginPhase();
    const auto prepare = [&](const auto& visit, const std::wstring& name) -> void {
        if (std::find(plan.begin(), plan.end(), name) != plan.end()) return;
        if (std::find(visiting.begin(), visiting.end(), name) != visiting.end() ||
            plan.size() + visiting.size() >= limit)
            throw std::wstring(L"Unexpected audio service dependency graph.");
        const auto state = control.settled(name);
        if (state == ServiceState::stopped && name != root) return;
        if (state != ServiceState::running)
            throw name + L": service is not running or is paused.";
        visiting.push_back(name);
        for (const auto& dependent : control.dependents(name)) visit(visit, dependent);
        visiting.pop_back();
        plan.push_back(name);
    };

    RestartResult result;
    try
    {
        prepare(prepare, root);
        touched.reserve(plan.size());
        control.beginPhase();
        for (const auto& name : plan)
        {
            if (control.settled(name) != ServiceState::running)
                throw name + L": service state changed before stop.";
            // Include a failed stop request in restoration because its final state may be uncertain.
            touched.push_back(name);
            control.stop(name);
            control.waitFor(name, ServiceState::stopped);
        }
    }
    catch (const std::wstring& error) { result.error = error; }

    // Use a separate time budget for restoration, even after a stop timeout.
    control.beginPhase();
    for (auto it = touched.rbegin(); it != touched.rend(); ++it)
    {
        try
        {
            const auto state = control.settled(*it);
            if (state == ServiceState::stopped) control.start(*it);
            else if (state != ServiceState::running) throw *it + L": unexpected restoration state.";
            control.waitFor(*it, ServiceState::running);
        }
        catch (const std::wstring& error)
        {
            if (result.error.empty()) result.error = error;
            result.unrestored.push_back(*it);
        }
    }
    return result;
}

inline bool offerRestart(unsigned confirmedChanges) { return confirmedChanges != 0; }
}
