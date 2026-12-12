#pragma once
#include <string>

namespace manager::boot
{
int dispatch();
int configure(bool enable, const std::wstring& sid, const std::wstring& session);
}
