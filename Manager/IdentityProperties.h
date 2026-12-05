#pragma once
#include "DeviceIdentity.h"
#include <mmdeviceapi.h>

namespace manager
{
DeviceIdentity readIdentity(IMMDevice* device);
}
