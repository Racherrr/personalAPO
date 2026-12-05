#pragma once
#include <windows.h>

namespace manager
{
// A short-lived exclusion boundary shared with the protected PowerShell installer.
// Possession grants no authority. Fail without waiting if another transaction is active.
class DevLifecycleLock
{
public:
    DevLifecycleLock()
    {
        handle_ = CreateMutexExW(nullptr, L"Global\\personalAPO.DevLifecycle.v1", 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
        if (!handle_) return;
        const auto result = WaitForSingleObject(handle_, 0);
        acquired_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~DevLifecycleLock()
    {
        if (acquired_) ReleaseMutex(handle_);
        if (handle_) CloseHandle(handle_);
    }
    DevLifecycleLock(const DevLifecycleLock&) = delete;
    DevLifecycleLock& operator=(const DevLifecycleLock&) = delete;
    explicit operator bool() const { return acquired_; }
private:
    HANDLE handle_{};
    bool acquired_{};
};
}
