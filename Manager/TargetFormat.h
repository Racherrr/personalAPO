#pragma once
#include "Recovery.h"
#include <algorithm>
#include <sstream>

namespace manager::targetFormat
{
constexpr wchar_t Header[] = L"personalAPO-targets-v4";
constexpr wchar_t V3[] = L"personalAPO-targets-v3";
constexpr wchar_t PreviousHeader[] = L"personalAPO-targets-v2";
constexpr wchar_t LegacyHeader[] = L"personalAPO-targets-v1";

inline std::vector<std::wstring*> identityFields(manager::Target& target)
{
    auto& i = target.identity;
    return {&target.logicalId, &i.guid, &i.stable, &i.container, &i.parent, &i.physical,
        &i.hardware, &i.interfaceId, &i.unique, &i.serial, &target.transaction};
}

inline bool validId(const std::wstring& id)
{
    return !id.empty() && id.size() <= manager::EndpointIdLimit &&
        id.find_first_of(L"\t\r\n") == std::wstring::npos && id.find(L'\0') == std::wstring::npos;
}
inline bool validGuid(const std::wstring& value)
{
    if (value.size() != 38 || value.front() != L'{' || value.back() != L'}') return false;
    for (size_t n = 1; n < 37; ++n)
    {
        const auto c = value[n];
        if (n == 9 || n == 14 || n == 19 || n == 24) { if (c != L'-') return false; }
        else if (!(c >= L'0' && c <= L'9') && !(c >= L'A' && c <= L'F') && !(c >= L'a' && c <= L'f')) return false;
    }
    return true;
}

constexpr size_t MaxChars = TargetLimit * (12 * (EndpointIdLimit + 1) + 16) + 64;
inline bool decode(const std::wstring& contents, std::vector<Target>& targets, bool& enabled, bool& current)
{
    if (contents.empty() || contents.size() > MaxChars || contents.back() != L'\n') return false;
    std::wistringstream lines(contents);
    std::wstring line;
    if (!std::getline(lines, line) || (line != Header && line != V3 && line != PreviousHeader && line != LegacyHeader)) return false;
    const bool legacy = line == LegacyHeader;
    enabled = false;
    current = line == Header;
    if (current || line == V3)
    {
        if (!std::getline(lines, line)) return false;
        if (current ? (line != L"mode=off" && line != L"mode=approval") :
            (line != L"auto=0" && line != L"auto=1")) return false;
        enabled = current && line == L"mode=approval";
    }
    std::vector<Target> read;
    while (std::getline(lines, line))
    {
        if (read.size() == TargetLimit || line.size() < 3 || line[1] != L'\t' ||
            (line[0] != L'I' && line[0] != L'O')) return false;
        Target target{line[0] == L'I' ? Direction::input : Direction::output, line.substr(2)};
        if (current)
        {
            const auto start = target.id.find(L'\t');
            if (start == std::wstring::npos) return false;
            const auto intent = target.id.find(L'\t', start + 1);
            if (intent == std::wstring::npos || intent + 2 >= target.id.size() ||
                target.id[intent+1] < L'0' || target.id[intent+1] > L'3' || target.id[intent+2] != L'\t') return false;
            target.intent = static_cast<RegistrationIntent>(target.id[intent+1] - L'0');
            auto pos = intent + 3;
            for (auto* field : identityFields(target))
            {
                if (pos > target.id.size()) return false;
                auto end = target.id.find(L'\t', pos);
                if (end == std::wstring::npos) end = target.id.size();
                *field = target.id.substr(pos, end - pos);
                if (!field->empty() && !validId(*field)) return false;
                pos = end + 1;
            }
            if (pos != target.id.size() + 1) return false;
            target.id.resize(intent);
        }
        if (!legacy)
        {
            const auto split = target.id.rfind(L'\t');
            if (split == std::wstring::npos || split + 3 != target.id.size()) return false;
            for (size_t i = split + 1; i < target.id.size(); ++i)
            {
                if (target.id[i] < L'0' || target.id[i] > L'9') return false;
                target.observedSlots = target.observedSlots * 10 + static_cast<unsigned>(target.id[i] - L'0');
            }
            target.id.resize(split);
        }
        if (!validId(target.id) || std::find(read.begin(), read.end(), target) != read.end()) return false;
        if (current)
        {
            for (auto& c : target.logicalId) if (c >= L'a' && c <= L'f') c -= L'a' - L'A';
            if ((!target.transaction.empty() && target.transaction != L"offered" && !validGuid(target.transaction)) ||
                (target.intent == RegistrationIntent::registered && !validGuid(target.identity.guid))) return false;
            if (!validGuid(target.logicalId) ||
                std::any_of(read.begin(), read.end(), [&](const auto& previous) {
                    return previous.logicalId == target.logicalId;
                })) return false;
        }

        read.push_back(std::move(target));
    }
    targets = std::move(read);
    return true;
}

inline bool encode(const std::vector<Target>& targets, bool autoEnabled, std::wstring& data)
{
    if (targets.size() > TargetLimit) return false;
    data = std::wstring(Header) + (autoEnabled ? L"\nmode=approval\n" : L"\nmode=off\n");
    for (auto target : targets)
    {
        if (!validId(target.id) || target.observedSlots > 99) return false;
        data += (target.direction == Direction::input ? L"I\t" : L"O\t") + target.id + L'\t' +
            (target.observedSlots < 10 ? L"0" : L"") + std::to_wstring(target.observedSlots) + L'\t' + std::to_wstring(static_cast<unsigned>(target.intent));
        if (!validGuid(target.logicalId)) return false;
        for (const auto* field : identityFields(target))
        {
            if (!field->empty() && !validId(*field)) return false;
            data += L'\t' + *field;
        }
        data += L'\n';
    }
    return true;
}
}
