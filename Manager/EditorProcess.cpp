#include "EditorProcess.h"
#include "UiMessage.h"
#include "RecoveryIdentity.h"
#include <shellapi.h>
#include <utility>

namespace manager
{
HWND EditorProcess::editorWindow() const
{
    HWND editor{};
    EnumWindows([](HWND candidate, LPARAM argument) -> BOOL {
        if (!GetPropW(candidate, manager::EditorWindowProperty)) return TRUE;
        DWORD pid{};
        GetWindowThreadProcessId(candidate, &pid);
        if (!sameRecoveryUserSession(pid)) return TRUE;
        *reinterpret_cast<HWND*>(argument) = candidate;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&editor));
    return editor;
}

bool EditorProcess::notifyEditor(HWND owner, HWND editor, const std::wstring& request)
{
    COPYDATASTRUCT command{};
    command.dwData = manager::EditorCommand;
    command.cbData = static_cast<DWORD>((request.size() + 1) * sizeof(wchar_t));
    command.lpData = const_cast<wchar_t*>(request.c_str());
    DWORD_PTR accepted{};
    return SendMessageTimeoutW(editor, WM_COPYDATA, reinterpret_cast<WPARAM>(owner),
        reinterpret_cast<LPARAM>(&command), SMTO_ABORTIFHUNG | SMTO_BLOCK, 700, &accepted) && accepted;
}

void EditorProcess::open(HWND owner, const std::wstring& request)
{
    if (const auto editor = editorWindow())
    {
        DWORD pid{};
        GetWindowThreadProcessId(editor, &pid);
        if (pid && request != L"--cycle") AllowSetForegroundWindow(pid);
        notifyEditor(owner, editor, request);
        return;
    }
    if (process_)
    {
        if (WaitForSingleObject(process_, 0) == WAIT_TIMEOUT) return;
        CloseHandle(std::exchange(process_, nullptr));
    }
    if (request.find_first_of(L"\"\\\r\n") != std::wstring::npos) return;
    wchar_t executable[32768]{};
    const auto length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
    if (!length || length >= ARRAYSIZE(executable)) return;
    const std::wstring module(executable, length);
    const auto directory = module.substr(0, module.find_last_of(L'\\') + 1);
    const auto path = directory + L"PersonalApoUI.exe";
    const auto args = request.empty() ? std::wstring(L"--managed") : L"--managed \"" + request + L"\"";
    SHELLEXECUTEINFOW launch{};
    launch.cbSize = sizeof(launch);
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    launch.hwnd = owner;
    launch.lpVerb = L"open";
    launch.lpFile = path.c_str();
    launch.lpParameters = args.c_str();
    launch.lpDirectory = directory.c_str();
    launch.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&launch))
        process_ = launch.hProcess;
    else
    {
        const auto error = GetLastError();
        const auto message = L"편집기를 시작할 수 없습니다. (Windows 오류 " + std::to_wstring(error) +
            L")\n\n" + path + L"\n\npersonalAPO-app 폴더의 personalAPO.exe를 실행하세요.";
        MessageBoxW(owner, message.c_str(), L"personalAPO Manager", MB_OK | MB_ICONERROR);
    }
}

EditorProcess::~EditorProcess() { reset(); }

DWORD EditorProcess::status() const
{
    return process_ ? WaitForSingleObject(process_, 0) : WAIT_OBJECT_0;
}

void EditorProcess::reset()
{
    if (process_) CloseHandle(std::exchange(process_, nullptr));
}
}
