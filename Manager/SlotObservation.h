#pragma once

#include <windows.h>
#include "DeviceState.h"

namespace manager
{
std::wstring endpointPath(const std::wstring& guid, bool capture);
std::wstring fxValueName(unsigned index);
std::wstring apoSlotGuid(unsigned index);
Presence observeSlots(const std::wstring& endpointPath, unsigned& observed, bool& emptySlots);
bool verifySlots(HKEY key, unsigned mask);
bool compatible(HKEY key, unsigned mask);
bool hasInstallHistory(const std::wstring& endpointPath);
}
