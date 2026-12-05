#include "../Manager/TargetFormat.h"
#include <cassert>

using namespace manager;
int main()
{
    constexpr auto guid = L"{A0000000-0000-0000-0000-000000000001}";
    std::vector<Target> targets;
    bool enabled{}, current{};
    for (const auto* sample : {L"personalAPO-targets-v1\nO\told\n",
        L"personalAPO-targets-v2\nI\told\t01\n", L"personalAPO-targets-v3\nauto=1\nO\told\t03\n"})
    {
        assert(targetFormat::decode(sample, targets, enabled, current));
        assert(!current && !enabled && targets.size() == 1 && targets[0].intent == RegistrationIntent::legacy);
    }
    auto& first = targets.front();
    first.logicalId = first.identity.guid = guid;
    first.identity.stable = L"stable";
    first.intent = RegistrationIntent::registered;
    std::wstring text;
    assert(targetFormat::encode(targets, true, text));
    assert(targetFormat::decode(text, targets, enabled, current));
    assert(current && enabled && targets[0].selected() && targets[0].identity.stable == L"stable");
    bool enriched = false;
    DeviceIdentity live = targets[0].identity;
    live.parent = L"HDAUDIO\\FUNC_01\\42";
    assert(rememberIdentity(targets[0].identity, live, &enriched) && enriched);
    targets[0].observedSlots = 4;
    targets[0].transaction = L"offered"; // cancellation survives Manager restart
    assert(targetFormat::encode(targets, true, text) && targetFormat::decode(text, targets, enabled, current));
    assert(targets[0].selected() && !targets[0].canOfferApproval());
    assert(targets[0].logicalId == guid && targets[0].id == L"old" && targets[0].observedSlots == 4);
    assert(targets[0].identity.parent == live.parent);
    targets[0].transaction = guid;
    assert(!targets[0].selected());
    targets[0].transaction.clear();
    targets[0].intent = RegistrationIntent::unregistered;
    assert(targetFormat::encode(targets, false, text) && targetFormat::decode(text, targets, enabled, current));
    assert(!targets[0].selected() && !enabled && targets[0].id == L"old");
    assert(!targetFormat::decode(text + text.substr(text.find(L"O\t")), targets, enabled, current));
    assert(!targetFormat::decode(text.substr(0,text.size()-2), targets, enabled, current));
    assert(!targetFormat::decode(std::wstring(targetFormat::MaxChars+1,L'x'), targets, enabled, current));
    assert(!targetFormat::decode(L"personalAPO-targets-v4\nmode=full\n", targets, enabled, current));
}
