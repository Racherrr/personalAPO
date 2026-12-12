#include "OutputAnalysis.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>
#ifdef Q_OS_WIN
#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>
#endif

using namespace Qt::StringLiterals;

namespace ui
{
SpectrumMeter::SpectrumMeter(int size) : samples_(size == 8192 ? 8192 : 4096),
    right_(samples_.size()), window_(samples_.size()), fft_(samples_.size()), roots_(samples_.size() / 2), reversed_(samples_.size())
{
    constexpr double pi = 3.14159265358979323846;
    for (size_t i = 0, j = 0; i < samples_.size(); ++i)
    {
        reversed_[i] = j;
        for (size_t bit = samples_.size() / 2; bit; bit /= 2)
        {
            j ^= bit;
            if (j & bit) break;
        }
        window_[i] = static_cast<float>(.5 - .5 * std::cos(2 * pi * i / samples_.size()));
        scale_ += window_[i];
    }
    for (size_t i = 0; i < roots_.size(); ++i)
        roots_[i] = std::polar(1.f, static_cast<float>(-2 * pi * i / samples_.size()));
}

void SpectrumMeter::push(const float* channels, int count, bool stereo)
{
    // The spectrum uses mono or stereo channel power. For surround layouts it
    // uses the first channel, while the aggregate meter reads every channel.
    const auto safe = [](float value) { return std::isfinite(value) ? value : 0; };
    for (int i = 0; i < count; ++i)
    {
        const auto meter = stereo && count == 2 ? i : 0;
        peaks_[meter] = std::max(peaks_[meter], std::abs(safe(channels[i])));
    }
    samples_[cursor_] = count > 0 ? safe(channels[0]) : 0;
    right_[cursor_] = stereo && count == 2 ? safe(channels[1]) : 0;
    if (samples_[cursor_] != 0 || right_[cursor_] != 0) remainingSignal_ = samples_.size();
    else if (remainingSignal_) --remainingSignal_;
    if (++cursor_ == samples_.size()) cursor_ = 0;
}

void SpectrumMeter::clearSignal()
{
    // A stalled loopback stream leaves no new samples. Preserve peak hold and averaging.
    if (!remainingSignal_) return;
    std::fill(samples_.begin(), samples_.end(), 0.f);
    std::fill(right_.begin(), right_.end(), 0.f);
    remainingSignal_ = 0;
}

OutputMeasurement SpectrumMeter::measure(int rate, int meterChannels, int spectrumMode, double elapsed)
{
    OutputMeasurement result;
    result.rate = rate;
    meterChannels = std::clamp(meterChannels, 1, 2);
    result.meterChannels = meterChannels;
    result.active = true;
    for (int i = 0; i < meterChannels; ++i)
    {
        const auto decay = static_cast<float>(std::pow(10., -2.4 * elapsed));
        displayed_[i] = std::max(peaks_[i], displayed_[i] * decay);
        holdSeconds_[i] = std::max(0., holdSeconds_[i] - elapsed);
        if (peaks_[i] >= hold_[i])
        {
            hold_[i] = peaks_[i];
            holdSeconds_[i] = .65;
        }
        else if (holdSeconds_[i] == 0) hold_[i] = std::max(displayed_[i], hold_[i] * decay);
        result.peaks[i] = displayed_[i];
        result.peakHold[i] = hold_[i];
    }
    peaks_ = {};
    if (!spectrumMode) return result;
    if (!remainingSignal_ && spectrumMode == 1)
    {
        result.spectrum.assign(fft_.size() / 2 + 1, -120.f);
        return result;
    }
    if (remainingSignal_) transform(samples_);
    result.spectrum.resize(fft_.size() / 2 + 1);
    const auto weight = static_cast<float>(1 - std::exp(-elapsed / .65));
    if (spectrumMode == 2 && average_.empty()) average_.resize(result.spectrum.size());
    const auto powerAt = [&](size_t i) {
        const auto normalization = (i == 0 || i == fft_.size() / 2 ? 1.f : 2.f) / scale_;
        return std::norm(fft_[i]) * normalization * normalization;
    };
    if (remainingSignal_ && meterChannels == 2)
    {
        for (size_t i = 0; i < result.spectrum.size(); ++i) result.spectrum[i] = powerAt(i) * .5f;
        transform(right_);
    }
    for (size_t i = 0; i < result.spectrum.size(); ++i)
    {
        auto power = !remainingSignal_ ? 0.f : meterChannels == 2 ? result.spectrum[i] + powerAt(i) * .5f : powerAt(i);
        if (spectrumMode == 2)
        {
            average_[i] += weight * (power - average_[i]);
            power = average_[i];
        }
        result.spectrum[i] = 10 * std::log10(std::max(power, 1e-12f));
    }
    return result;
}

void SpectrumMeter::transform(const std::vector<float>& samples)
{
    for (size_t i = 0; i < fft_.size(); ++i)
        fft_[reversed_[i]] = samples[(cursor_ + i) % samples.size()] * window_[i];
    for (size_t length = 2; length <= fft_.size(); length *= 2)
        for (size_t start = 0; start < fft_.size(); start += length)
            for (size_t i = 0; i < length / 2; ++i)
            {
                const auto pair = start + i + length / 2;
                const auto rotated = fft_[pair] * roots_[i * fft_.size() / length];
                fft_[pair] = fft_[start + i] - rotated;
                fft_[start + i] += rotated;
            }
}

struct OutputAnalysis::Worker
{
    std::mutex lock;
    OutputMeasurement measurement;
    std::thread thread;
#ifdef Q_OS_WIN
    HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    void run(QString endpoint, int mode, int size);
#endif
    ~Worker()
    {
#ifdef Q_OS_WIN
        if (stopEvent) SetEvent(stopEvent);
#endif
        if (thread.joinable()) thread.join();
#ifdef Q_OS_WIN
        if (stopEvent) CloseHandle(stopEvent);
#endif
    }
    void publish(OutputMeasurement next)
    {
        const std::lock_guard guard(lock);
        next.sequence = measurement.sequence + 1;
        measurement = std::move(next);
    }
};

#ifdef Q_OS_WIN
namespace
{
struct AudioFormat
{
    int rate{}, channels{}, bytes{}, validBits{};
    bool floating{}, stereo{};
};

AudioFormat readFormat(const WAVEFORMATEX& format)
{
    AudioFormat result;
    result.rate = format.nSamplesPerSec;
    result.channels = format.nChannels;
    result.bytes = format.wBitsPerSample / 8;
    result.validBits = format.wBitsPerSample;
    result.stereo = result.channels == 2;
    result.floating = format.wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    bool pcm = format.wFormatTag == WAVE_FORMAT_PCM;
    if (format.wFormatTag == WAVE_FORMAT_EXTENSIBLE && format.cbSize >= 22)
    {
        const auto& extended = reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(format);
        const GUID floatType{WAVE_FORMAT_IEEE_FLOAT, 0, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
        const GUID pcmType{WAVE_FORMAT_PCM, 0, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
        result.floating = IsEqualGUID(extended.SubFormat, floatType);
        pcm = IsEqualGUID(extended.SubFormat, pcmType);
        result.validBits = extended.Samples.wValidBitsPerSample;
        result.stereo &= extended.dwChannelMask == 0x00000003U /* front left and front right */;
    }
    if (result.rate < 8000 || result.rate > 384000 || result.channels < 1 || result.channels > 32 ||
        result.bytes * result.channels != format.nBlockAlign || result.bytes * 8 != format.wBitsPerSample ||
        result.validBits < 8 || result.validBits > format.wBitsPerSample ||
        (result.floating ? result.bytes != 4 || result.validBits != 32 : !pcm || result.bytes < 2 || result.bytes > 4))
        return {};
    return result;
}

float decode(const BYTE* bytes, const AudioFormat& format)
{
    if (format.floating)
    {
        float sample{};
        std::memcpy(&sample, bytes, sizeof(sample));
        return sample;
    }
    // WAVEFORMATEXTENSIBLE PCM valid bits are left-aligned in the container.
    std::uint32_t bits = 0;
    for (int i = 0; i < format.bytes; ++i) bits |= static_cast<std::uint32_t>(bytes[i]) << (i * 8);
    const int width = format.bytes * 8;
    const std::int64_t signedValue = (bits & (std::uint32_t{1} << (width - 1))) ?
        static_cast<std::int64_t>(bits) - (std::int64_t{1} << width) : bits;
    const auto valid = signedValue / (std::int64_t{1} << (width - format.validBits));
    return static_cast<float>(std::ldexp(static_cast<double>(valid), 1 - format.validBits));
}
}

void OutputAnalysis::Worker::run(QString endpoint, int mode, int size)
{
    using Microsoft::WRL::ComPtr;
    using Clock = std::chrono::steady_clock;
    const auto fail = [this](const QString& description, HRESULT hr = S_OK) {
        OutputMeasurement next;
        next.error = FAILED(hr) ? description + u" (0x%1)"_s.arg(static_cast<quint32>(hr), 8, 16, QChar('0')) : description;
        publish(std::move(next));
    };
    const HRESULT apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(apartment)) { fail(u"Core Audio 초기화 실패"_s, apartment); return; }
    struct Uninitialize { ~Uninitialize() { CoUninitialize(); } } com;
    ComPtr<IMMDeviceEnumerator> enumerator;
    ComPtr<IMMDevice> device;
    ComPtr<IMMEndpoint> direction;
    ComPtr<IAudioClient> audio;
    ComPtr<IAudioCaptureClient> capture;
    EDataFlow flow{};
    DWORD state{};
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(enumerator.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = enumerator->GetDevice(reinterpret_cast<LPCWSTR>(endpoint.utf16()), device.GetAddressOf());
    if (SUCCEEDED(hr)) hr = device.As(&direction);
    if (SUCCEEDED(hr)) hr = direction->GetDataFlow(&flow);
    if (SUCCEEDED(hr)) hr = device->GetState(&state);
    if (FAILED(hr) || flow != eRender || state != DEVICE_STATE_ACTIVE)
    {
        fail(u"선택한 출력 장치를 열 수 없습니다."_s, hr);
        return;
    }
    if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) return;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, reinterpret_cast<void**>(audio.GetAddressOf()));
    WAVEFORMATEX* raw{};
    if (SUCCEEDED(hr)) hr = audio->GetMixFormat(&raw);
    const std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> mix(raw, CoTaskMemFree);
    if (FAILED(hr) || !mix) { fail(u"출력 믹스 형식을 읽을 수 없습니다."_s, hr); return; }
    const auto format = readFormat(*mix);
    if (!format.rate) { fail(u"지원하지 않는 출력 형식입니다."_s); return; }
    const auto ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!ready) { fail(u"오디오 캡처 이벤트를 만들 수 없습니다."_s, HRESULT_FROM_WIN32(GetLastError())); return; }
    const std::unique_ptr<void, decltype(&CloseHandle)> readyHandle(ready, CloseHandle);
    hr = audio->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        0, 0, mix.get(), nullptr);
    if (SUCCEEDED(hr)) hr = audio->SetEventHandle(ready);
    if (SUCCEEDED(hr)) hr = audio->GetService(IID_PPV_ARGS(capture.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = audio->Start();
    if (FAILED(hr)) { fail(u"WASAPI 루프백을 시작할 수 없습니다."_s, hr); return; }
    struct StopAudio { IAudioClient* audio; ~StopAudio() { audio->Stop(); } } running{audio.Get()};
    SpectrumMeter meter(size);
    auto last = Clock::now();
    auto lastPacket = last;
    auto lastFormatCheck = last;
    const HANDLE events[]{stopEvent, ready};
    while (true)
    {
        const auto wait = WaitForMultipleObjects(2, events, FALSE, OutputAnalysisIntervalMs);
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_FAILED || WaitForSingleObject(stopEvent, 0) == WAIT_FAILED)
        { fail(u"오디오 캡처 대기 실패"_s); break; }
        UINT32 frames{};
        for (int batch = 0; batch < 64 && WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT; ++batch)
        {
            hr = capture->GetNextPacketSize(&frames);
            if (FAILED(hr) || !frames) break;
            BYTE* packet{};
            DWORD flags{};
            hr = capture->GetBuffer(&packet, &frames, &flags, nullptr, nullptr);
            if (FAILED(hr)) break;
            lastPacket = Clock::now();
            std::array<float, 32> samples{};
            for (UINT32 frame = 0; frame < frames; ++frame)
            {
                if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
                    for (int channel = 0; channel < format.channels; ++channel)
                        samples[channel] = decode(packet + frame * mix->nBlockAlign + channel * format.bytes, format);
                meter.push(samples.data(), format.channels, format.stereo);
            }
            hr = capture->ReleaseBuffer(frames);
            if (FAILED(hr)) break;
        }
        if (FAILED(hr)) { fail(u"출력 장치가 중단되었거나 형식이 변경되었습니다. 분석을 다시 시작하세요."_s, hr); break; }
        const auto now = Clock::now();
        if (now - lastFormatCheck >= std::chrono::seconds(2))
        {
            lastFormatCheck = now;
            WAVEFORMATEX* current{};
            hr = device->GetState(&state);
            ComPtr<IAudioClient> probe;
            if (SUCCEEDED(hr) && state == DEVICE_STATE_ACTIVE)
                hr = device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                    reinterpret_cast<void**>(probe.GetAddressOf()));
            if (SUCCEEDED(hr) && probe) hr = probe->GetMixFormat(&current);
            const std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> checked(current, CoTaskMemFree);
            if (FAILED(hr) || state != DEVICE_STATE_ACTIVE || !checked ||
                checked->cbSize != mix->cbSize ||
                std::memcmp(mix.get(), checked.get(), sizeof(WAVEFORMATEX) + mix->cbSize))
            {
                fail(u"출력 장치가 변경되었습니다. 분석을 다시 시작하세요."_s, hr);
                break;
            }
        }
        if (now - last < std::chrono::milliseconds(OutputAnalysisIntervalMs)) continue;
        if (now - lastPacket > std::chrono::milliseconds(100)) meter.clearSignal();
        publish(meter.measure(format.rate, format.stereo ? 2 : 1, mode,
            std::chrono::duration<double>(now - last).count()));
        last = now;
    }
}
#endif

OutputAnalysis::OutputAnalysis() = default;
OutputAnalysis::~OutputAnalysis() = default;

void OutputAnalysis::start(const QString& endpoint, int mode, int size)
{
    stop();
    worker_ = std::make_unique<Worker>();
#ifdef Q_OS_WIN
    if (worker_->stopEvent && !endpoint.isEmpty())
    {
        try
        {
            worker_->thread = std::thread([worker = worker_.get(), endpoint, mode, size] {
                try { worker->run(endpoint, mode, size); }
                catch (...) { worker->publish({u"오디오 분석을 계속할 수 없습니다."_s, {}, {}, 0, 0, false}); }
            });
            return;
        }
        catch (const std::system_error&) {}
    }
#else
    Q_UNUSED(endpoint);
    Q_UNUSED(mode);
    Q_UNUSED(size);
#endif
    worker_->measurement.error = u"이 환경에서 출력 분석을 시작할 수 없습니다."_s;
}

void OutputAnalysis::stop() { worker_.reset(); }

OutputMeasurement OutputAnalysis::latest() const
{
    if (!worker_) return {};
    const std::lock_guard guard(worker_->lock);
    return worker_->measurement;
}
}
