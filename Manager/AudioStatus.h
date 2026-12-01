#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include "Recovery.h"

namespace manager
{
struct AudioStatus
{
    EndpointList outputs;
    EndpointList inputs;
    std::wstring registrationAndConfig;
    std::wstring configFile;
    Registration registration{Registration::unknown};
    Presence config{Presence::unknown};
    std::vector<std::wstring> diagnostics;
};
AudioStatus readAudioStatus(IMMDeviceEnumerator* enumerator, bool machineOnly = false);
std::wstring endpointRegistryPath(IMMDevice* device, Direction direction);
bool verifySlots(HKEY key, unsigned mask);
bool compatible(HKEY key, unsigned mask);
bool hasInstallHistory(const std::wstring& endpointPath);
bool eligible(IMMDevice* device, Direction direction);
const wchar_t* previewSlotRepair(IMMDeviceEnumerator* enumerator, const Target& target);
std::wstring fxValueName(unsigned index);
std::wstring apoSlotGuid(unsigned index);
std::wstring formatAudioStatus(const AudioStatus& status);
std::wstring describeRemoval(IMMDeviceEnumerator* enumerator, const std::wstring& id);
}
