#pragma once
#include "RecoveryIdentity.h"
#include <shellapi.h>

namespace manager::gameKeys
{
inline constexpr wchar_t key[] = L"Software\\personalAPO";
inline constexpr wchar_t setting[] = L"GameShortcut";
inline DWORD preference()
{
    DWORD value{}, bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER,key,setting,RRF_RT_REG_DWORD,nullptr,&value,&bytes) == ERROR_SUCCESS ? value : 2;
}
inline bool remember(DWORD value)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER,key,setting,REG_DWORD,&value,sizeof(value)) == ERROR_SUCCESS;
}
inline std::wstring folder()
{
    wchar_t pf[MAX_PATH]{}, module[32768]{};
    DWORD bytes = sizeof(pf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE,L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion",L"ProgramFilesDir",
        RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,nullptr,pf,&bytes) || !GetModuleFileNameW(nullptr,module,ARRAYSIZE(module))) return {};
    const auto dir = std::wstring(pf) + L"\\personalAPO\\";
    if (_wcsicmp(module,(dir + L"personalAPO.exe").c_str()) ||
        GetFileAttributesW((dir + L"PersonalApoShortcut.exe").c_str()) == INVALID_FILE_ATTRIBUTES) return {};
    return dir;
}
inline void start()
{
    if (preference() != 1 || folder().empty()) return;
    wchar_t sys[MAX_PATH]{};
    if (!GetSystemDirectoryW(sys,MAX_PATH)) return;
    const auto exe = std::wstring(sys) + L"\\schtasks.exe";
    auto args = L"schtasks.exe /Run /TN personalAPO.Shortcut." + recoveryUserSid();
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,sys,&si,&pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}
inline void configure(HWND window, bool first)
{
    const auto dir = folder();
    if (dir.empty()) return;
    const bool enable = preference() != 1;
    const auto message = enable ?
        L"관리자 권한으로 실행된 게임에서도 프리셋 단축키를 사용할까요?\n\n이 계정에 단축키 전용 예약 작업을 등록합니다. Manager를 실행하면 함께 시작하며, 지정한 키의 전환 요청만 전달합니다. 트레이의 ‘게임 단축키’에서 끌 수 있습니다." :
        L"게임 단축키 모듈을 종료하고 자동 실행 등록을 해제할까요?\n일반 단축키는 계속 사용할 수 있습니다.";
    const int answer = MessageBoxW(window,message,L"personalAPO · 게임 단축키",MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (answer != IDYES)
    {
        if (first && answer == IDNO) remember(0);
        return;
    }
    wchar_t sys[MAX_PATH]{};
    if (!GetSystemDirectoryW(sys,MAX_PATH)) return;
    const auto exe = std::wstring(sys) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    const auto args = L"-NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File \"" + dir +
        L"GameShortcut.ps1\" -Mode " + (enable ? L"Enable" : L"Disable") + L" -Sid " + recoveryUserSid();
    SHELLEXECUTEINFOW info{sizeof(info)};
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    info.hwnd = window;
    info.lpVerb = L"runas";
    info.lpFile = exe.c_str();
    info.lpParameters = args.c_str();
    info.lpDirectory = sys;
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info)) return;
    DWORD code{};
    const bool ok = WaitForSingleObject(info.hProcess,30000) == WAIT_OBJECT_0 &&
        GetExitCodeProcess(info.hProcess,&code) && !code;
    CloseHandle(info.hProcess);
    if (!ok || !remember(enable ? 1 : 0))
        MessageBoxW(window,L"게임 단축키 설정을 완료하지 못했습니다. 같은 관리자 계정으로 다시 시도하세요.",L"personalAPO",MB_ICONWARNING);
}
}
