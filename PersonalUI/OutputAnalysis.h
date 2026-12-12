#pragma once

#include <QString>
#include <array>
#include <complex>
#include <cstdint>
#include <memory>
#include <vector>

namespace ui
{
// Studio-only analysis cadence; capture remains independent of the APO audio thread.
inline constexpr int OutputAnalysisIntervalMs = 16;
struct OutputMeasurement
{
    QString error;
    std::array<float, 2> peaks{};
    std::vector<float> spectrum;
    int rate{}, meterChannels{};
    bool active{};
    std::array<float, 2> peakHold{};
    std::uint64_t sequence{};
};

class SpectrumMeter
{
public:
    explicit SpectrumMeter(int size);
    void push(const float* channels, int count, bool stereo);
    void clearSignal();
    OutputMeasurement measure(int rate, int meterChannels, int spectrumMode, double elapsed);

private:
    void transform(const std::vector<float>& samples);
    std::vector<float> samples_, right_, window_, average_;
    std::vector<std::complex<float>> fft_, roots_;
    std::vector<size_t> reversed_;
    std::array<float, 2> peaks_{}, displayed_{}, hold_{};
    std::array<double, 2> holdSeconds_{};
    size_t cursor_{}, remainingSignal_{};
    float scale_{};
};

class OutputAnalysis
{
public:
    OutputAnalysis();
    ~OutputAnalysis();
    void start(const QString& endpoint, int mode, int size);
    void stop();
    OutputMeasurement latest() const;

private:
    struct Worker;
    std::unique_ptr<Worker> worker_;
};
}
