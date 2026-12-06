#include "../PersonalUI/OutputAnalysis.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

int main()
{
    using ui::SpectrumMeter;
    for (const int size : {4096, 8192})
    {
        constexpr int rate = 48000, bin = 128;
        constexpr double pi = 3.14159265358979323846;
        SpectrumMeter meter(size);
        for (int i = 0; i < size * 3; ++i)
        {
            const auto signal = .5f * static_cast<float>(std::sin(2 * pi * bin * i / size));
            const float stereo[]{signal, -signal};
            meter.push(stereo, 2, true);
        }
        const auto data = meter.measure(rate, 2, 1, .034);
        assert(data.active && data.rate == rate && data.meterChannels == 2);
        assert(data.spectrum.size() == static_cast<size_t>(size / 2 + 1));
        assert(std::max_element(data.spectrum.begin() + 1, data.spectrum.end()) - data.spectrum.begin() == bin);
        assert(std::abs(data.spectrum[bin] + 6.0206) < .01);
        assert(std::abs(data.peaks[0] - .5) < 1e-5 && std::abs(data.peaks[1] - .5) < 1e-5);
        const auto decay = meter.measure(rate, 2, 0, .1);
        assert(decay.spectrum.empty() && decay.peaks[0] < .5 && decay.peakHold[0] == .5);
        assert(meter.measure(rate, 2, 0, .8).peakHold[0] < .5);
        assert(meter.measure(rate, 2, 2, .034).spectrum[bin] < data.spectrum[bin]);
    }
    SpectrumMeter surround(2048);
    const float samples[]{.25f, -.75f, std::numeric_limits<float>::quiet_NaN(), .1f};
    surround.push(samples, 4, false);
    const auto data = surround.measure(44100, 1, 0, .05);
    assert(data.meterChannels == 1 && data.peaks[0] == .75f && data.peaks[1] == 0);
    ui::OutputAnalysis analysis;
    analysis.start({}, 1, 4096);
    analysis.stop();
    analysis.stop();
    assert(!analysis.latest().active && analysis.latest().spectrum.empty());
}
