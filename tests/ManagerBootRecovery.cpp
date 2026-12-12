#include "Manager/BootPolicy.h"
#include <cassert>

using namespace manager;
using namespace manager::boot;

struct Fake
{
    unsigned writes{}, reversed{}, starts{}, releaseCount{}, checkCount{}, window{10};
    bool startOk{true}, verifyOk{true}, restoreOk{true}, lockOk{true};
    RepairResult second{RepairResult::success};
    bool allowed() { return ++checkCount <= window; }
    bool reserve() { return lockOk; }
    bool release() { ++releaseCount; return true; }
    RepairResult write(unsigned i) { ++writes; return i == 1 ? second : RepairResult::success; }
    bool reverse(unsigned i) { ++reversed; return restoreOk; }
    bool restart(Sample&) { ++starts; return startOk; }
    bool verify(unsigned) { return verifyOk; }
};

int main()
{
    assert(inWindow(10000, true, false));
    assert(!inWindow(120000, true, false) && !inWindow(3, true, true) && !inWindow(1, false, false));
    StartupOffer offer;
    assert(!offer.allows(L"out", 1));
    offer.begin(1000);
    offer.initial.insert(L"out");
    assert(offer.allows(L"out", 2000) && !offer.allows(L"hotplug", 2000) && !offer.allows(L"out", 6000));
    offer.close();
    assert(!offer.allows(L"out", 3000));
    const Grant grant{L"{01234567-89AB-CDEF-0123-456789ABCDEF}", std::wstring(64, L'a'), std::wstring(64, L'0')};
    std::vector<Grant> grants;
    assert(parse(grant.line(), grants) && grants.size() == 1 && grants.front().line() == grant.line());
    assert(!parse(grant.line() + grant.line(), grants) && grants.empty());
    assert(!parse(grant.line() + L"truncated", grants) && !parse(L"../relative hash hash\n", grants));
    Target target{Direction::output, L"out", 20};
    target.intent = RegistrationIntent::registered;
    target.identity.guid = grant.guid;
    assert(selectable(target));
    target.transaction = L"pending";
    assert(!selectable(target));
    target.transaction.clear();
    target.direction = Direction::input;
    assert(!selectable(target));
    target.direction = Direction::output;
    target.intent = RegistrationIntent::unregistered;
    assert(!selectable(target));
    using D = manager::boot::Decision;
    assert(decide(true, true, Presence::missing, true, 0, 20) == D::repair);
    assert(decide(true, true, Presence::found, false, 20, 20) == D::healthy);
    assert(decide(false, true, Presence::missing, true, 0, 20) == D::skip);
    assert(decide(true, false, Presence::missing, true, 0, 20) == D::skip);
    assert(decide(true, true, Presence::unknown, true, 0, 20) == D::skip);
    assert(decide(true, true, Presence::found, false, 4, 20) == D::skip);
    assert(decide(true, true, Presence::missing, false, 0, 20) == D::skip);
    auto batch = [](Fake& mock) { Sample s; s.candidates = 2; return applyBatch(mock, s); };
    Fake normal;
    assert(batch(normal) == Outcome::restored && normal.writes == 2 && normal.starts == 1 && normal.releaseCount == 1);
    Fake locked;
    locked.lockOk = false;
    assert(batch(locked) == Outcome::blocked && !locked.writes);
    Fake login;
    login.window = 2;
    assert(batch(login) == Outcome::rolledBack && login.reversed == 2 && !login.starts);
    Fake failed;
    failed.second = RepairResult::planChanged;
    assert(batch(failed) == Outcome::rolledBack && failed.reversed == 1 && !failed.starts);
    Fake unsafe;
    unsafe.second = RepairResult::rolledBack;
    unsafe.restoreOk = false;
    assert(batch(unsafe) == Outcome::uncertain && !unsafe.releaseCount);
    Fake restart;
    restart.startOk = false;
    assert(batch(restart) == Outcome::restartFailed && !restart.releaseCount);
    Fake verification;
    verification.verifyOk = false;
    assert(batch(verification) == Outcome::verificationFailed && !verification.releaseCount);
    Sample s;
    std::wstring text;
    for (s.utc = 1; s.utc <= 35; ++s.utc) text = append(text, s);
    assert(validLog(text) && std::count(text.begin(), text.end(), L'\n') == 33);
    assert(text.find(L"\n4,") == std::wstring(Header).size() - 1);
    assert(!validLog(text + L"=custom,123\n") && !validLog(text + L"user\n"));
    assert(append(L"malformed", s) == Header + s.row());
}
