#include "../PersonalUI/OutputAnalysis.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <chrono>
#include <cstdio>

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
        const auto average = meter.measure(rate, 2, 2, .034).spectrum[bin];
        assert(average < data.spectrum[bin]);
        meter.clearSignal();
        meter.clearSignal();
        const auto fading = meter.measure(rate, 2, 2, .65).spectrum[bin];
        assert(std::abs(fading - average + 4.34294) < .001);
        const auto quiet = meter.measure(rate, 2, 1, .016);
        assert(quiet.spectrum.size() == data.spectrum.size());
        for (auto level : quiet.spectrum) assert(level == -120.f);
        const float right[]{0.f, .75f}, zero[]{0.f, 0.f};
        meter.push(right, 2, true);
        for (int i = 0; i < size / 2; ++i) meter.push(zero, 2, true);
        const auto resumed = meter.measure(rate, 2, 1, .016);
        assert(resumed.spectrum[bin] > -120.f && resumed.peaks[1] == .75f);
        for (int i = 0; i < size / 2; ++i) meter.push(zero, 2, true);
        assert(meter.measure(rate, 2, 1, .016).spectrum == quiet.spectrum);
    }
    if (qEnvironmentVariableIsSet("PERSONALAPO_BENCH_UI"))
    {
        SpectrumMeter meter(8192);
        for (int run = 0; run < 3; ++run)
        {
            const auto start = std::chrono::steady_clock::now();
            for (int frame = 0; frame < 500; ++frame)
            {
                meter.clearSignal();
                assert(meter.measure(48000, 2, 1, .016).spectrum.size() == 4097);
            }
            const auto duration = std::chrono::steady_clock::now() - start;
            std::printf("Silent stereo 8192, 500 frames %lld us\n",
                std::chrono::duration_cast<std::chrono::microseconds>(duration).count());
        }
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
