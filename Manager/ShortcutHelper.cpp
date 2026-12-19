#include "CycleShortcut.h"
#include "RecoveryIdentity.h"
#include <cwchar>

namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
HWND target{};
UINT command{}, relay{};
manager::CycleShortcut shortcut;
manager::ShortcutEdge edge;

bool elevated(DWORD pid)
{
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid), CloseHandle);
    HANDLE raw{};
    if (!process || !OpenProcessToken(process.get(), TOKEN_QUERY, &raw)) return false;
    Handle token(raw, CloseHandle);
    TOKEN_ELEVATION info{};
    DWORD bytes{};
    return GetTokenInformation(raw, TokenElevation, &info, sizeof(info), &bytes) && info.TokenIsElevated;
}

unsigned modifiers()
{
    const auto held = [](int k) { return (GetAsyncKeyState(k) & 0x8000) != 0; };
    return (held(VK_CONTROL) ? MOD_CONTROL : 0) | (held(VK_SHIFT) ? MOD_SHIFT : 0) |
        (held(VK_MENU) ? MOD_ALT : 0) | (held(VK_LWIN) || held(VK_RWIN) ? MOD_WIN : 0);
}

bool refresh(HWND window)
{
    DWORD_PTR value{};
    if (!SendMessageTimeoutW(target, command, manager::ReadCycleShortcut, 0,
            SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, &value)) return false;
    manager::CycleShortcut next{static_cast<unsigned>(value)};
    if (!next.valid()) return false;
    if (next.enabled() != shortcut.enabled())
    {
        RAWINPUTDEVICE keyboard{1,6,next.enabled() ? DWORD(RIDEV_INPUTSINK) : DWORD(RIDEV_REMOVE),
            next.enabled() ? window : nullptr};
        if (!RegisterRawInputDevices(&keyboard,1,sizeof(keyboard))) return false;
    }
    if (next.value != shortcut.value) edge = {};
    shortcut = next;
    return true;
}

LRESULT CALLBACK handler(HWND window, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_INPUT && shortcut.enabled())
    {
        RAWINPUT input{};
        UINT size = sizeof(input);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(l), RID_INPUT, &input, &size,
                sizeof(RAWINPUTHEADER)) != UINT(-1) && input.header.dwType == RIM_TYPEKEYBOARD &&
            input.data.keyboard.VKey == shortcut.key() &&
            edge.matches(shortcut, input.data.keyboard.VKey, (input.data.keyboard.Flags & RI_KEY_BREAK) != 0, modifiers()))
        {
            DWORD pid{};
            const HWND front = GetForegroundWindow();
            if (front && GetWindowThreadProcessId(front, &pid) && elevated(pid) && front == GetForegroundWindow())
                PostMessageW(target, relay, shortcut.value, GetMessageTime());
        }
    }
    return DefWindowProcW(window,msg,w,l);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32) || !elevated(GetCurrentProcessId())) return 1;
    Handle singleton(CreateMutexW(nullptr, FALSE, L"Local\\personalAPO.ShortcutHelper.v1"), CloseHandle);
    if (!singleton || GetLastError() == ERROR_ALREADY_EXISTS) return 2;
    target = FindWindowW(manager::ManagerWindowClass, L"personalAPO Manager");
    DWORD pid{};
    if (!target || !GetWindowThreadProcessId(target, &pid) || !sameRecoveryUserSession(pid)) return 3;
    Handle managerProcess(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid),CloseHandle);
    wchar_t path[32768]{}, own[32768]{};
    DWORD length = ARRAYSIZE(path);
    if (!managerProcess || !QueryFullProcessImageNameW(managerProcess.get(),0,path,&length) ||
        !GetModuleFileNameW(nullptr,own,ARRAYSIZE(own))) return 4;
    const std::wstring self(own);
    if (_wcsicmp(path,(self.substr(0,self.find_last_of(L'\\')+1)+L"personalAPO.exe").c_str())) return 5;
    command = RegisterWindowMessageW(manager::UiMessageName);
    relay = RegisterWindowMessageW(manager::ElevatedCycleMessage);
    WNDCLASSW cls{};
    cls.hInstance = instance;
    cls.lpfnWndProc = handler;
    cls.lpszClassName = L"personalAPO.ShortcutHelper";
    if (!relay || !command || !RegisterClassW(&cls)) return 6;
    HWND window = CreateWindowW(cls.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,nullptr);
    if (!window) return 7;
    unsigned failures{};
    ULONGLONG next{};
    while (WaitForSingleObject(managerProcess.get(),0) == WAIT_TIMEOUT)
    {
        const auto now = GetTickCount64();
        if (now >= next)
        {
            DWORD owner{};
            if (!GetWindowThreadProcessId(target,&owner) || owner != pid) break;
            if (refresh(window)) failures = 0;
            else if (++failures >= 10) return 8;
            next = now + 750;
        }
        MSG msg{};
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE))
        {
            if (msg.message == WM_QUIT) return 0;
            DispatchMessageW(&msg);
        }
        HANDLE wait = managerProcess.get();
        MsgWaitForMultipleObjects(1,&wait,FALSE,750,QS_ALLINPUT);
    }
    return 0;
}
