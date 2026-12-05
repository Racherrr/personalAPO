// Run unelevated. Only the randomly named, volatile HKCU fixture is modified.
#include "../Manager/RegistryWatcher.h"
#include <objbase.h>
#include <cassert>
#include <string>

int wmain()
{
    GUID nonce{};
    wchar_t name[39]{};
    assert(SUCCEEDED(CoCreateGuid(&nonce)) && StringFromGUID2(nonce, name, 39));
    const std::wstring base = std::wstring(L"Software\\personalAPO-WatcherTest-") + name;
    HKEY root{};
    assert(RegCreateKeyExW(HKEY_CURRENT_USER, base.c_str(), 0, nullptr, REG_OPTION_VOLATILE,
        KEY_ALL_ACCESS, nullptr, &root, nullptr) == ERROR_SUCCESS);
    HWND window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    assert(window);
    manager::RegistryWatcher watcher;
    const auto arm = [&] { assert(watcher.update(window, {base + L"\\FX"}, HKEY_CURRENT_USER)); };
    const auto receive = [&] {
        MSG msg{};
        const auto deadline = GetTickCount64() + 2000;
        while (!PeekMessageW(&msg, window, manager::RegistryWatcher::message, manager::RegistryWatcher::message, PM_REMOVE))
        {
            assert(GetTickCount64() < deadline);
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 25, QS_POSTMESSAGE);
        }
    };
    for (int cycle = 0; cycle < 2; ++cycle)
    {
        arm();
        HKEY child{};
        assert(RegCreateKeyExW(root, L"FX", 0, nullptr, REG_OPTION_VOLATILE, KEY_ALL_ACCESS, nullptr, &child, nullptr) == ERROR_SUCCESS);
        receive();
        arm();
        for (DWORD n = 0; n < 32; ++n)
            assert(RegSetValueExW(child, L"fixture", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&n), sizeof(n)) == ERROR_SUCCESS);
        receive();
        MSG extra{};
        assert(!PeekMessageW(&extra, window, manager::RegistryWatcher::message, manager::RegistryWatcher::message, PM_REMOVE));
        arm();
        RegCloseKey(child);
        assert(RegDeleteKeyW(root, L"FX") == ERROR_SUCCESS);
        receive();
    }
    watcher.stop();
    DestroyWindow(window);
    RegCloseKey(root);
    assert(RegDeleteKeyW(HKEY_CURRENT_USER, base.c_str()) == ERROR_SUCCESS);
}
