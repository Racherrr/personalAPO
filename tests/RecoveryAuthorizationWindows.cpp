// Read-only checks; run in an ordinary x64 Developer PowerShell.
#include "../Manager/RecoveryAuthorization.h"
#include <cassert>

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
}
