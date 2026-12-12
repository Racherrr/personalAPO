// Read-only integration probe. Never create services, save policy or print identifiers.
#include "Manager/BootEnrollment.h"
#include <cstdio>

int wmain()
{
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    const auto dir = manager::authorization::bin();
    int error{};
    std::wstring names, verify;
    auto policy = manager::boot::enroll(dir, names, error);
    std::vector<manager::boot::Grant> grants;
    const bool valid = !policy.empty() && manager::boot::parse(policy, grants) &&
        manager::boot::enroll(dir, verify, error) == policy && verify == names;
    std::printf("Boot eligibility: %zu verified outputs, status=%d, stable=%d\n", grants.size(), error, valid);
    CoUninitialize();
    return valid ? 0 : 2;
}
