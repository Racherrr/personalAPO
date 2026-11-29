#pragma once

#include <windows.h>
#include <mmdeviceapi.h>
#include <string>

namespace manager
{
std::wstring readAudioStatus(IMMDeviceEnumerator* enumerator);
}
