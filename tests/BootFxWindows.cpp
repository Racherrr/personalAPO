#include "../Manager/BootEnrollment.h"
#include <cstdio>

using namespace manager;

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #test); return 1; } } while (false)

static repair::Key create(HKEY parent, const wchar_t* name)
{
    HKEY key{};
    DWORD disposition{};
    if (RegCreateKeyExW(parent, name, 0, nullptr, REG_OPTION_VOLATILE, KEY_READ | KEY_WRITE, nullptr,
            &key, &disposition) == ERROR_SUCCESS && disposition != REG_CREATED_NEW_KEY)
    {
        RegCloseKey(key);
        key = nullptr;
    }
    return repair::Key(key, RegCloseKey);
}

static int exercise(HKEY root)
{
    auto fx = create(root, L"fx");
    auto history = create(root, L"history");
    CHECK(fx && history);
    auto child = create(fx.get(), L"OEM");
    CHECK(child);
    const auto write = [](HKEY key, const std::wstring& name, DWORD value) {
        return RegSetValueExW(key, name.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value),
            sizeof(value)) == ERROR_SUCCESS;
    };
    CHECK(write(history.get(), L"history", 1) && write(child.get(), L"value", 1));
    for (int i = 0; i < 135; ++i) CHECK(write(fx.get(), std::to_wstring(i), i));
    const wchar_t modes[] = L"{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}\0";
    const auto multi = [&](const std::wstring& name) {
        return RegSetValueExW(fx.get(), name.c_str(), 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(modes),
            sizeof(modes)) == ERROR_SUCCESS;
    };
    for (unsigned i : {5, 6, 7}) CHECK(multi(fxValueName(i)));
    for (unsigned i : {5, 7}) CHECK(multi(L"{d3993a3f-99c2-4402-b5ec-a92a0367664b}," + std::to_wstring(i)));
    CHECK(!boot::compositeList(modes, ARRAYSIZE(modes) - 1));
    auto own = apoSlotGuid(0);
    own.push_back(0);
    CHECK(!boot::compositeList(own.c_str(), own.size() + 1));
    CHECK(!verifySlots(fx.get(), 0) && boot::layout(fx.get(), 0));
    ReconstructionPlan plan{20, 0, {}, boot::FxTree{}.hash(fx.get(), 0), registryDigest(history.get()), {}, true};
    const auto valid = [&] { return plan.matches(fx.get(), history.get(), 0); };
    CHECK(valid());
    CHECK(write(child.get(), L"value", 2) && !valid());
    CHECK(write(child.get(), L"value", 1) && valid());
    CHECK(write(history.get(), L"history", 2) && !valid());
    CHECK(write(history.get(), L"history", 1) && valid());
    CHECK(write(fx.get(), fxValueName(0), 1) && !valid());
    CHECK(RegDeleteValueW(fx.get(), fxValueName(0).c_str()) == ERROR_SUCCESS && valid());
    repair::Transaction tx;
    HKEY raw{};
    CHECK(RegOpenKeyTransactedW(root, L"fx", 0, KEY_QUERY_VALUE | KEY_SET_VALUE | READ_CONTROL |
        KEY_ENUMERATE_SUB_KEYS, &raw, tx.handle, nullptr) == ERROR_SUCCESS);
    repair::Key staged(raw, RegCloseKey);
    CHECK(plan.matches(raw, history.get(), 0));
    for (unsigned i : {2, 4})
    {
        const auto guid = apoSlotGuid(i);
        CHECK(RegSetValueExW(raw, fxValueName(i).c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(guid.c_str()),
            static_cast<DWORD>((guid.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
        if (i == 2) CHECK(!plan.matches(raw, history.get(), 0) && !plan.matches(raw, history.get(), 20));
    }
    CHECK(plan.matches(raw, history.get(), 20));
    CHECK(RollbackTransaction(tx.handle) && valid());
    return 0;
}

int main()
{
    GUID guid{};
    wchar_t text[39]{};
    CHECK(SUCCEEDED(CoCreateGuid(&guid)) && StringFromGUID2(guid, text, ARRAYSIZE(text)) == 39);
    const auto path = std::wstring(L"Software\\PersonalApoFxTest-") + text;
    auto root = create(HKEY_CURRENT_USER, path.c_str());
    CHECK(root);
    const int result = exercise(root.get());
    root.reset();
    CHECK(RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()) == ERROR_SUCCESS);
    return result;
}
