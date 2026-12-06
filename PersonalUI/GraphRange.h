#pragma once
#include <algorithm>
#include <cmath>

namespace ui
{
inline double responseGainRange(double maxGain, double positivePeak = 0, double baseline = 0)
{
    return std::max(6., std::ceil(std::max({maxGain, positivePeak, std::abs(baseline)}) + 2.));
}
}
