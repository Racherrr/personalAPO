// Read-only Windows fixture. Join on a typed endpoint GUID and direction.
#include "../Manager/IdentityProperties.h"
#include "../Manager/SlotObservation.h"
#include "../Manager/SlotRepair.h"
#include <objbase.h>
#include <wrl/client.h>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <memory>

int wmain(int argc, wchar_t** argv)
{
    if (argc != 3) return 2;
    const std::wstring direction = argv[1];
    if (direction != L"Render" && direction != L"Capture") return 2;
    const bool capture = direction == L"Capture";
    GUID guid{};
    wchar_t canonical[39]{};
    if (FAILED(IIDFromString(argv[2], &guid)) || !StringFromGUID2(guid, canonical, 39)) return 2;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 3;
    struct Apartment { ~Apartment() { CoUninitialize(); } } apartment;
    _setmode(_fileno(stdout), _O_U16TEXT);
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
    Microsoft::WRL::ComPtr<IMMDeviceCollection> devices;
    UINT count{};
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator.GetAddressOf()))) ||
        FAILED(enumerator->EnumAudioEndpoints(capture ? eCapture : eRender, DEVICE_STATE_ACTIVE, devices.GetAddressOf())) ||
        FAILED(devices->GetCount(&count))) return 3;
    Microsoft::WRL::ComPtr<IMMDevice> matched;
    for (UINT i = 0; i < count; ++i)
    {
        Microsoft::WRL::ComPtr<IMMDevice> endpoint;
        if (FAILED(devices->Item(i, endpoint.GetAddressOf()))) return 3;
        const auto activeGuid = manager::readIdentityGuid(endpoint.Get());
        if (activeGuid.empty()) return 3;
        if (activeGuid != canonical) continue;
        if (matched) { std::wcout << L"Ambiguous active endpoint GUID\n"; return 4; }
        matched = std::move(endpoint);
    }
    if (!matched) { std::wcout << L"Active endpoint GUID not found\n"; return 4; }
    std::vector<std::wstring> diagnostics;
    const auto live = manager::readIdentity(matched.Get(), &diagnostics);
    LPWSTR raw{};
    const auto hr = matched->GetId(&raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> id(raw, CoTaskMemFree);
    std::wcout << L"Endpoint ID: " << (SUCCEEDED(hr) && raw ? raw : L"<unavailable>") <<
        L"\nEndpoint GUID: " << live.guid << L"\nStable ID: " << live.stable <<
        L"\nContainer ID: " << live.container << L"\nParent: " << live.parent <<
        L"\nPhysical: " << live.physical << L"\nHardware: " << live.hardware <<
        L"\nInterface function: " << live.interfaceId << L"\nUniqueID capability: " << live.unique <<
        L"\nUSB instance suffix: " << live.serial << L'\n';
    for (const auto& diagnostic : diagnostics) std::wcout << L"  " << diagnostic << L'\n';

    const auto path = manager::endpointPath(canonical, capture);
    unsigned mask{};
    bool empty{};
    const auto presence = manager::observeSlots(path, mask, empty);
    const auto mode = manager::slotMode(mask, capture);
    std::wcout << L"APO binding: " << (presence == manager::Presence::found ? L"present" :
        presence == manager::Presence::missing ? L"missing" : L"unavailable") <<
        L"\nObserved slot mask: " << mask << L"\nChild APOs version 2: " << manager::hasInstallHistory(path) << L'\n';
    if (mode == manager::SlotMode::captureSfxManual)
        std::wcout << L"Capture SFX (FX 5). MFX/EFX selection cannot be inferred from this slot. Manual-only.\n";
    else if (!manager::knownMode(mask, capture))
        std::wcout << L"No supported live slot pattern. An absent pattern by itself does not determine eligibility.\n";
    else std::wcout << L"Supported slot pattern. R1 additionally requires protected evidence and runtime preflight.\n";
    return live.guid == canonical && SUCCEEDED(hr) && raw ? 0 : 3;
}
