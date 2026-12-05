#pragma once

#include <windows.h>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace manager
{
// Each key has a one-shot registered wait. Rebind before taking the next snapshot.
class RegistryWatcher
{
public:
    static constexpr UINT message = WM_APP + 8;
    bool update(HWND window, const std::set<std::wstring>& paths, HKEY root = HKEY_LOCAL_MACHINE);
    void stop() { entries_.clear(); }

private:
    struct Entry;
    std::map<std::wstring, std::shared_ptr<Entry>> entries_;
};
}
