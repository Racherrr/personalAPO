#include "ManagerProcess.h"
#include "IdentityProperties.h"
#include "MigrationJournal.h"
#include <algorithm>
#include <iterator>

namespace manager
{
// Unprivileged preference IPC. Even a valid message cannot authorize a machine change.
bool Manager::recordIntent(HWND sender, const COPYDATASTRUCT* data)
{
    if (!data || data->dwData != IntentMessage || !data->lpData || data->cbData < 80 * sizeof(wchar_t) ||
        data->cbData > (40 + 40 * TargetLimit) * sizeof(wchar_t) || data->cbData % sizeof(wchar_t) ||
        !sender || sender != editor_.editorWindow() || migrationPending() || !settings_.loaded()) return false;
    const std::wstring packet(static_cast<const wchar_t*>(data->lpData), data->cbData / sizeof(wchar_t));
    if (packet.size() % 40 || packet.find(L'\0') != std::wstring::npos || packet[39] != L':') return false;
    const bool begin = packet.front() == L'B';
    const bool cancel = packet.front() == L'X';
    if (!begin && !cancel && packet.front() != L'C') return false;
    GUID transaction{};
    const auto token = packet.substr(1, 38);
    if (FAILED(IIDFromString(token.c_str(), &transaction))) return false;

    auto next = targets_;
    std::set<std::wstring> seen;
    const auto live = readAudioStatus(notifications_.enumerator(), true);
    for (size_t pos = 40; pos < packet.size(); pos += 40)
    {
        if ((packet[pos] != L'I' && packet[pos] != L'O') ||
            (packet[pos + 1] != L'0' && packet[pos + 1] != L'1')) return false;
        const auto direction = packet[pos] == L'I' ? Direction::input : Direction::output;
        const bool registered = packet[pos + 1] == L'1';
        const auto guid = packet.substr(pos + 2, 38);
        GUID parsed{};
        if (FAILED(IIDFromString(guid.c_str(), &parsed))) return false;
        wchar_t canonical[39]{};
        if (!StringFromGUID2(parsed, canonical, 39) || !seen.insert(canonical).second || seen.size() > TargetLimit) return false;
        const auto& list = direction == Direction::input ? live.inputs : live.outputs;
        const auto same = [&](const auto& endpoint) { return endpoint.guid == canonical; };
        const auto device = std::find_if(list.active.begin(), list.active.end(), same);
        if (!list.complete || device == list.active.end() || std::count_if(list.active.begin(), list.active.end(), same) != 1)
            return false;
        Target key{direction, device->id};
        auto it = std::find(next.begin(), next.end(), key);
        if (it == next.end())
        {
            if (!begin || next.size() >= TargetLimit || !TargetSettings::assignLogicalId(key)) return false;
            key.intent = RegistrationIntent::unregistered;
            next.push_back(key);
            it = std::prev(next.end());
        }
        Microsoft::WRL::ComPtr<IMMDevice> endpoint;
        if (!notifications_.enumerator() || FAILED(notifications_.enumerator()->GetDevice(device->id.c_str(), endpoint.GetAddressOf())))
            return false;
        auto identity = readIdentity(endpoint.Get());
        if (identity.guid != canonical || (!it->identity.guid.empty() &&
            matchIdentity(true, true, it->identity, identity) != IdentityMatch::exact)) return false;
        if (begin)
        {
            if (!rememberIdentity(it->identity, identity)) return false;
            it->transaction = token;
        }
        else if (cancel && it->transaction == token) it->transaction.clear();
        else
        {
            if (cancel || it->transaction != token ||
                live.registration != Registration::present ||
                device->apoBinding != (registered ? Presence::found : Presence::missing)) return false;
            it->observedSlots = registered ? device->observedSlots : 0;
            it->intent = registered ? RegistrationIntent::registered : RegistrationIntent::unregistered;
            it->transaction.clear();
        }
    }
    if (!settings_.save(next, autoEnabled_)) return false;
    targets_ = std::move(next);
    refreshStatus({});
    return true;
}
}
