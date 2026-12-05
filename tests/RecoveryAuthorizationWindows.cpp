// Read-only checks; run in an ordinary x64 Developer PowerShell.
#include "../Manager/RecoveryAuthorization.h"
#include <cassert>
#include <shellapi.h>

int wmain()
{
    using namespace manager::authorization;
    assert(receiptPath(L"C:\\protected", L"..\\outside", false).empty());
    assert(receiptPath({}, L"{00000000-0000-0000-0000-000000000001}", true).empty());
    const std::wstring guid = L"{00000000-0000-0000-0000-000000000001}";
    assert(receiptPath(L"C:\\protected", guid, true) != receiptPath(L"C:\\protected", guid, false));
    Receipt denied;
    denied.attempts = 2;
    assert(!available(denied));
    denied.attempts = 1;
    denied.last = utcSeconds();
    assert(!available(denied));
    denied.last -= 31;
    assert(available(denied));
    denied.last = utcSeconds() + 100;
    assert(!available(denied));
    assert(!protectedObject(fs::temp_directory_path()));
    Receipt arbitrary;
    assert(!load(fs::temp_directory_path() / L"nonexistent-untrusted.r1", arbitrary));
    assert(!bound(arbitrary, 3, L"endpoint", guid, {}));
    assert(!recoveryUnblocked({}));
    const std::wstring opaque = L"endpoint with spaces \" and trailing slash\\";
    const auto command = L"helper.exe " + quoteRecoveryArgument(opaque) + L" SID";
    int arguments{};
    const auto parsed = CommandLineToArgvW(command.c_str(), &arguments);
    assert(parsed && arguments == 3 && parsed[1] == opaque);
    LocalFree(parsed);
    Receipt prior;
    prior.sid = L"approving SID";
    prior.endpoint = L"opaque ID";
    prior.mask = 1;
    prior.history.assign(64, L'a');
    prior.attempts = 2;
    auto observed = prior;
    observed.parent = L"new optional evidence";
    assert(sameScope(prior, observed, guid));
    observed.mask = 4;
    assert(!sameScope(prior, observed, guid));
    observed = prior;
    observed.sid = L"other user";
    assert(!sameScope(prior, observed, guid));
    observed = prior;
    observed.history[0] = L'b';
    assert(!sameScope(prior, observed, guid));
}
