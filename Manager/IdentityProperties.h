#pragma once
#include "DeviceIdentity.h"
#include <mmdeviceapi.h>
#include <vector>

namespace manager
{
std::wstring readIdentityGuid(IMMDevice* device);
DeviceIdentity readIdentity(IMMDevice* device, std::vector<std::wstring>* diagnostics = nullptr);
}
