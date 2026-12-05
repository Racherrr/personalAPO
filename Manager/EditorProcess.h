#pragma once
#include <windows.h>
#include <string>

namespace manager
{
class EditorProcess
{
public:
    EditorProcess() = default;
    EditorProcess(const EditorProcess&) = delete;
    EditorProcess& operator=(const EditorProcess&) = delete;
    ~EditorProcess();
    HWND editorWindow() const;
    bool notifyEditor(HWND owner, HWND editor, const std::wstring& request);
    void open(HWND owner, const std::wstring& request);
    DWORD status() const;
    void reset();

private:
    HANDLE process_{};
};
}
