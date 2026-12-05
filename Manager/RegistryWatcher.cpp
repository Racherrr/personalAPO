#include "RegistryWatcher.h"

namespace manager
{
struct RegistryWatcher::Entry
{
    HWND window{};
    HKEY key{};
    HANDLE event{}, wait{};
    ~Entry()
    {
        if (wait) UnregisterWaitEx(wait, INVALID_HANDLE_VALUE);
        if (key) RegCloseKey(key);
        if (event) CloseHandle(event);
    }
    static void CALLBACK signal(void* context, BOOLEAN)
    {
        PostMessageW(static_cast<Entry*>(context)->window, message, 0, 0);
    }
};

bool RegistryWatcher::update(HWND window, const std::set<std::wstring>& paths, HKEY root)
{
    for (auto it = entries_.begin(); it != entries_.end(); )
    {
        if (!paths.count(it->first) || WaitForSingleObject(it->second->event, 0) != WAIT_TIMEOUT)
            it = entries_.erase(it);
        else ++it;
    }
    bool complete = true;
    for (const auto& target : paths)
    {
        if (entries_.count(target)) continue;
        auto entry = std::make_shared<Entry>();
        entry->window = window;
        auto path = target;
        while (!path.empty())
        {
            const auto result = RegOpenKeyExW(root, path.c_str(), 0,
                KEY_NOTIFY | KEY_WOW64_64KEY, &entry->key);
            if (result == ERROR_SUCCESS) break;
            if (result != ERROR_FILE_NOT_FOUND && result != ERROR_PATH_NOT_FOUND) break;
            const auto slash = path.rfind(L'\\');
            if (slash == std::wstring::npos) break;
            path.resize(slash);
        }
        // Watch only the nearest existing ancestor's immediate children if the key is absent.
        // Recheck after arming to close the create-before-arm race.
        entry->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!entry->key || !entry->event || RegNotifyChangeKeyValue(entry->key, FALSE,
                REG_NOTIFY_CHANGE_NAME | (path == target ? REG_NOTIFY_CHANGE_LAST_SET : 0),
                entry->event, TRUE) != ERROR_SUCCESS ||
            !RegisterWaitForSingleObject(&entry->wait, entry->event, Entry::signal, entry.get(),
                INFINITE, WT_EXECUTEONLYONCE))
        {
            complete = false;
            continue;
        }
        if (path != target)
        {
            const auto child = target.substr(0, target.find(L'\\', path.size() + 1));
            HKEY probe{};
            if (RegOpenKeyExW(root, child.c_str(), 0, KEY_NOTIFY | KEY_WOW64_64KEY, &probe) == ERROR_SUCCESS)
            {
                RegCloseKey(probe);
                SetEvent(entry->event);
            }
        }
        entries_.emplace(target, std::move(entry));
    }
    return complete;
}
}
