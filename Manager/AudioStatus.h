#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include "DeviceState.h"

namespace manager
{
struct AudioStatus
{
    EndpointList outputs;
    EndpointList inputs;
    std::wstring registrationAndConfig;
    std::vector<std::wstring> diagnostics;
};
AudioStatus readAudioStatus(IMMDeviceEnumerator* enumerator);
std::wstring formatAudioStatus(const AudioStatus& status);
std::wstring describeRemoval(IMMDeviceEnumerator* enumerator, const std::wstring& id);
}
