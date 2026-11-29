#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include <string>
#include <vector>

namespace manager
{
struct AudioStatus
{
    std::wstring text;
    std::vector<std::wstring> diagnostics;
};
AudioStatus readAudioStatus(IMMDeviceEnumerator* enumerator);
}
