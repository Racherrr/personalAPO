#include "../DeviceSelector/AudioServiceRestart.h"

#include <cassert>
#include <map>

using activation::ServiceState;

struct Control
{
    std::map<std::wstring, ServiceState> states{{L"AudioSrv", ServiceState::running},
        {L"first", ServiceState::running}, {L"second", ServiceState::running}, {L"off", ServiceState::stopped}};
    std::vector<std::wstring> operations;
    std::wstring failStop, failStart, timeout;
    unsigned phases{};

    void beginPhase() { ++phases; }
    ServiceState settled(const std::wstring& name) { return states.at(name); }
    std::vector<std::wstring> dependents(const std::wstring& name)
    {
        if (name == L"AudioSrv") return {L"first", L"off"};
        if (name == L"first") return {L"second"};
        return {};
    }
    void stop(const std::wstring& name)
    {
        operations.push_back(L"-" + name);
        if (name == failStop) throw std::wstring(L"access denied");
        states[name] = ServiceState::stopped;
    }
    void start(const std::wstring& name)
    {
        operations.push_back(L"+" + name);
        if (name == failStart) throw std::wstring(L"start failed");
        states[name] = ServiceState::running;
    }
    void waitFor(const std::wstring& name, ServiceState expected)
    {
        if (name == timeout && expected == ServiceState::stopped) throw std::wstring(L"timeout");
        assert(states.at(name) == expected);
    }
};

int main()
{
    assert(!activation::offerRestart(0));
    assert(activation::offerRestart(1) && activation::offerRestart(12));
    Control normal;
    const auto result = activation::restartAudio(normal);
    assert(result.error.empty() && result.unrestored.empty());
    assert((normal.operations == std::vector<std::wstring>{
        L"-second", L"-first", L"-AudioSrv", L"+AudioSrv", L"+first", L"+second"}));
    assert(normal.states.at(L"off") == ServiceState::stopped);

    Control denied;
    denied.failStop = L"first";
    const auto failed = activation::restartAudio(denied);
    assert(failed.error == L"access denied" && failed.unrestored.empty());
    assert((denied.operations == std::vector<std::wstring>{L"-second", L"-first", L"+second"}));

    Control timedOut;
    timedOut.timeout = L"AudioSrv";
    timedOut.failStart = L"first";
    const auto timeout = activation::restartAudio(timedOut);
    assert(timeout.error == L"timeout" && timedOut.phases == 3);
    assert((timeout.unrestored == std::vector<std::wstring>{L"first"}));
    assert(timedOut.states.at(L"AudioSrv") == ServiceState::running);
    assert(timedOut.states.at(L"second") == ServiceState::running);

    Control paused;
    paused.states[L"first"] = ServiceState::paused;
    assert(!activation::restartAudio(paused).error.empty() && paused.operations.empty());
}
