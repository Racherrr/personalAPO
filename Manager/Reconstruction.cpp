#include "Reconstruction.h"
#include "BootFx.h"
#include "IdentityProperties.h"
#include <wrl/client.h>
#include <cwchar>

namespace manager
{
namespace
{
using Key = std::unique_ptr<std::remove_pointer_t<HKEY>, decltype(&RegCloseKey)>;

Key open(const std::wstring& path)
{
    HKEY key{};
    RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &key);
    return Key(key, RegCloseKey);
}

std::wstring modeValue(HKEY fx, unsigned slot)
{
    const auto key = L"{d3993a3f-99c2-4402-b5ec-a92a0367664b}," + std::to_wstring(slot);
    wchar_t buffer[1024]{};
    DWORD bytes = sizeof(buffer);
    if (RegGetValueW(fx, nullptr, key.c_str(), RRF_RT_REG_MULTI_SZ, nullptr, buffer, &bytes) != ERROR_SUCCESS ||
        bytes > sizeof(buffer) || bytes % sizeof(wchar_t))
        return L"조회 불가";
    std::wstring text;
    for (size_t pos = 0; pos < bytes / sizeof(wchar_t) && buffer[pos];)
    {
        const auto size = wcsnlen_s(buffer + pos, bytes / sizeof(wchar_t) - pos);
        if (!text.empty()) text += L", ";
        text.append(buffer + pos, size);
        pos += size + 1;
    }
    return text;
}
std::wstring childEffect(HKEY history, const wchar_t* key)
{
    wchar_t value[39]{};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(history, nullptr, key, RRF_RT_REG_SZ, nullptr, value, &bytes) != ERROR_SUCCESS)
        return L"조회 불가";
    if (!value[0]) return L"없음";
    GUID guid{};
    if (FAILED(IIDFromString(value, &guid))) return L"형식 확인 불가";
    return value;
}

}

std::wstring ReconstructionPlan::token() const
{
    return fx + history + std::to_wstring(expected) + L"-" + std::to_wstring(present);
}

bool ReconstructionPlan::matches(HKEY fxKey, HKEY historyKey, unsigned mask) const
{
    if (fx.empty() || history.empty() || !fxKey || !historyKey || (mask != present && mask != expected) ||
        !compatible(fxKey, expected)) return false;
    if (pinnedBoot)
        return !present && knownMode(expected, false) && boot::layout(fxKey, mask) &&
            boot::FxTree{}.hash(fxKey, mask) == fx && registryDigest(historyKey) == history;
    if (!verifySlots(fxKey, mask)) return false;
    std::vector<std::wstring> added;
    if (mask == expected)
        for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
        {
            if (!(addition() & (1U << i))) continue;
            const auto name = fxValueName(i);
            wchar_t value[39]{};
            DWORD bytes = sizeof(value), type{};
            if (RegQueryValueExW(fxKey, name.c_str(), nullptr, &type, reinterpret_cast<BYTE*>(value), &bytes) !=
                    ERROR_SUCCESS || type != REG_SZ || bytes != sizeof(value) ||
                value[38] != L'\0' || apoSlotGuid(i) != value) return false;
            added.push_back(name);
        }
    return registryDigest(fxKey, added, true) == fx && registryDigest(historyKey) == history;
}

std::optional<ReconstructionPlan> planSlotRepair(const Target& target, const authorization::Receipt& receipt)
{
    const auto fx = open(endpointPath(target.identity.guid, target.direction == Direction::input) + L"\\FxProperties");
    const auto history = open(historyKeyPath(target.identity.guid));
    if (!fx || !history) return std::nullopt;
    ReconstructionPlan plan{target.observedSlots, 0, target.identity.guid,
        registryDigest(fx.get(), {}, true), receipt.history, {}};
    return plan.matches(fx.get(), history.get(), 0) ? std::optional{std::move(plan)} : std::nullopt;
}

std::optional<ReconstructionPlan> planReconstruction(IMMDeviceEnumerator* enumerator, const Target& target,
    const authorization::Receipt& receipt, std::wstring& reason)
{
    reason = L"등록 의도, 동일 장치 또는 보호된 기록을 확인할 수 없습니다.";
    if (!enumerator || target.intent != RegistrationIntent::registered || !target.selected()) return std::nullopt;
    if (!reconstructableMode(target.direction, target.observedSlots))
    {
        reason = L"수동 관리 필요 · 확인된 Render SFX/MFX 또는 SFX/EFX 구성이 아닙니다.";
        return std::nullopt;
    }

    reason = L"활성 장치의 고유 ID·GUID 또는 전역 APO 및 설정을 확인할 수 없습니다.";
    Microsoft::WRL::ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDevice(target.id.c_str(), device.GetAddressOf())) ||
        !eligible(device.Get(), target.direction) || !sameEndpointId(device.Get(), target.id)) return std::nullopt;
    const auto live = readIdentity(device.Get());
    if (matchIdentity(true, true, target.identity, live) != IdentityMatch::exact) return std::nullopt;
    const auto snapshot = readAudioStatus(enumerator, true);
    if (!snapshot.outputs.complete || snapshot.registration != Registration::present ||
        snapshot.config != Presence::found) return std::nullopt;
    const auto& endpoints = snapshot.outputs.active;
    const auto found = std::find_if(endpoints.begin(), endpoints.end(), [&](const auto& endpoint) {
        return endpoint.id == target.id && endpoint.guid == live.guid;
    });
    if (found == endpoints.end() || std::any_of(endpoints.begin(), endpoints.end(), [](const auto& endpoint) {
            return endpoint.guid.empty();
        }) || std::count_if(endpoints.begin(), endpoints.end(), [&](const auto& endpoint) {
            return endpoint.id == target.id || endpoint.guid == live.guid;
        }) != 1) return std::nullopt;

    const auto path = endpointPath(live.guid, false);
    reason = L"수동 관리 필요 · 버전 2 설치 이력이 없거나 보호된 기록과 다릅니다.";
    if (!hasInstallHistory(path) ||
        !authorization::bound(receipt, target.observedSlots, target.id, live.guid, live)) return std::nullopt;
    const auto agrees = [](const auto& saved, const auto& current) { return !saved.empty() && saved == current; };
    if (!agrees(receipt.stable, live.stable) && !agrees(receipt.container, live.container) &&
        !agrees(receipt.physical, live.physical))
    {
        reason = L"수동 관리 필요 · Stable ID, Container ID 또는 물리 장치 증거를 재확인할 수 없습니다.";
        return std::nullopt;
    }
    reason = L"수동 관리 필요 · 한 슬롯의 부분 누락만 재구성할 수 있습니다.";
    if (classifyReconstruction(target, true, found->apoBinding, found->observedSlots, found->emptyFxSlots) !=
        ReconstructionCase::partialModernRender) return std::nullopt;

    ReconstructionPlan plan{target.observedSlots, found->observedSlots, live.guid, {}, receipt.history, {}};
    const auto fx = open(path + L"\\FxProperties");
    const auto history = open(historyKeyPath(live.guid));
    reason = L"수동 관리 필요 · 제조사/타사 슬롯, 다중 APO, 값 형식 또는 읽기 권한이 충돌합니다.";
    if (!fx || !history || !verifySlots(fx.get(), plan.present)) return std::nullopt;
    reason = L"수동 관리 필요 · 현재 처리 모드 또는 향상 기능 상태가 호환되지 않습니다.";
    if (!compatible(fx.get(), plan.expected)) return std::nullopt;
    reason = L"FX 값, 권한 또는 설치 이력을 읽는 동안 상태가 바뀌었거나 읽기 한도를 초과했습니다.";
    plan.fx = registryDigest(fx.get(), {}, true);
    if (plan.fx.empty()) return std::nullopt;

    plan.summary = L"출력 장치 등록 재구성 · " + found->name + L"\nEndpoint ID: " + target.id +
        L"\nGUID: " + live.guid + L"\nStable ID: " + live.stable + L"\nContainer ID: " + live.container +
        L"\n설치 모드: " + (plan.expected == 12 ? L"SFX/MFX" : L"SFX/EFX") +
        L"\n설치 이력: 버전 2 · 보호된 기록과 일치" +
        L"\n기록된 기존 Pre-mix: " + childEffect(history.get(), L"PreMixChild") +
        L" / Post-mix: " + childEffect(history.get(), L"PostMixChild") +
        L"\n향상 기능: 활성 또는 Windows 기본값";
    for (unsigned i = 0; i < ARRAYSIZE(FxSlots); ++i)
    {
        const auto bit = 1U << i;
        plan.summary += L"\nFX " + std::to_wstring(FxSlots[i]) + L": ";
        if (plan.present & bit) plan.summary += L"personalAPO REG_SZ " + apoSlotGuid(i);
        else if (plan.addition() & bit) plan.summary += L"비어 있음 → personalAPO REG_SZ " + apoSlotGuid(i);
        else plan.summary += L"비어 있음";
        if (plan.expected & bit) plan.summary += L" / 처리 모드 " + modeValue(fx.get(), FxSlots[i]);
    }
    plan.summary += L"\n검사한 FX 슬롯의 제조사·타사 값: 없음. 기존 OEM 이력과 나머지 FX 값은 보존합니다."
        L"\n재구성이 확인되면 오디오 서비스를 한 번 다시 시작합니다. 재생·녹음·통화가 잠시 중단됩니다.";
    if (!plan.matches(fx.get(), history.get(), plan.present)) return std::nullopt;
    reason.clear();
    return plan;
}
}
