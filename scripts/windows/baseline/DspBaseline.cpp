#include "FilterEngine.h"
#include "helpers/LogHelper.h"
#include "helpers/RegistryHelper.h"

#include <sndfile.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using Clock = std::chrono::steady_clock;
constexpr double Pi = 3.14159265358979323846;
constexpr double Tolerance = 2e-5;
constexpr std::array<float, 3> Impulse{0.5f, 0.25f, -0.125f};

struct Scenario
{
	const char* name;
	const char* config;
};

constexpr Scenario Scenarios[] = {
	{"bypass", "# Bypass\n"},
	{"preamp", "Preamp: -6 dB\n"},
	{"parametric-eq", "Filter: ON PK Fc 1000 Hz Gain 6 dB Q 1\n"},
	{"multi-filter", "Preamp: -6 dB\nFilter: ON PK Fc 1000 Hz Gain 6 dB Q 1\n"
	                 "Filter: ON PK Fc 3000 Hz Gain -3 dB Q 1.4\n"},
	{"convolution", "Convolution: impulse.wav\n"},
};

void peak(std::vector<double>& signal, unsigned channels, unsigned rate, double hz, double gain, double q)
{
	const double omega = 2 * Pi * hz / rate;
	const double alpha = std::sin(omega) / (2 * q);
	const double a = std::pow(10., gain / 40.);
	const double a0 = 1 + alpha / a;
	const double a1 = -2 * std::cos(omega) / a0;
	const double a2 = (1 - alpha / a) / a0;
	const double b0 = (1 + alpha * a) / a0;
	const double b2 = (1 - alpha * a) / a0;

	for (unsigned ch = 0; ch < channels; ++ch)
	{
		double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
		for (size_t i = ch; i < signal.size(); i += channels)
		{
			const double x = signal[i];
			const double y = b0 * x + a1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
			signal[i] = y;
			x2 = x1;
			x1 = x;
			y2 = y1;
			y1 = y;
		}
	}
}

std::vector<double> reference(const std::string& name, const std::vector<float>& input, unsigned channels, unsigned rate)
{
	std::vector<double> result(input.begin(), input.end());
	if (name == "preamp" || name == "multi-filter")
		for (double& sample : result)
			sample *= std::pow(10., -6. / 20.);
	if (name == "parametric-eq" || name == "multi-filter")
		peak(result, channels, rate, 1000, 6, 1);
	if (name == "multi-filter")
		peak(result, channels, rate, 3000, -3, 1.4);
	if (name == "convolution")
	{
		for (size_t i = 0; i < input.size(); ++i)
		{
			result[i] = 0;
			for (size_t tap = 0; tap < Impulse.size() && tap * channels <= i; ++tap)
				result[i] += static_cast<double>(Impulse[tap]) * input[i - tap * channels];
		}
	}
	return result;
}

double milliseconds(Clock::duration elapsed)
{
	return std::chrono::duration<double, std::milli>(elapsed).count();
}

void writeImpulse(const std::filesystem::path& path, unsigned rate)
{
	SF_INFO format{};
	format.samplerate = static_cast<int>(rate);
	format.channels = 1;
	format.format = SF_FORMAT_WAV | SF_FORMAT_FLOAT;
	SNDFILE* file = sf_wchar_open(path.c_str(), SFM_WRITE, &format);
	if (!file)
		throw std::runtime_error("Cannot create impulse.wav");
	const auto count = sf_writef_float(file, Impulse.data(), Impulse.size());
	const auto status = sf_close(file);
	if (count != static_cast<sf_count_t>(Impulse.size()) || status != 0)
		throw std::runtime_error("Cannot write impulse.wav");
}
}

int wmain(int argc, wchar_t** argv)
{
	try
	{
		if (argc != 7)
			throw std::runtime_error("Usage: DspBaseline output-dir sample-rate channels block-frames seconds trials");
		const std::filesystem::path directory(argv[1]);
		const unsigned rate = std::stoul(argv[2]), channels = std::stoul(argv[3]);
		const unsigned block = std::stoul(argv[4]), seconds = std::stoul(argv[5]), trials = std::stoul(argv[6]);
		if ((rate != 44100 && rate != 48000 && rate != 96000) || channels < 1 || channels > 2 ||
		    block < 16 || block > 4096 || seconds < 1 || seconds > 30 || trials < 1 || trials > 20 ||
		    (block & (block - 1)) != 0)
			throw std::runtime_error("Invalid measurement parameters (block size must be a power of two)");
		// Original initialize() reads this even when an explicit config file is supplied.
		if (RegistryHelper::readValue(APP_REGPATH, L"ConfigPath").empty())
			throw std::runtime_error("Original FilterEngine requires an existing nonempty ConfigPath (read-only)");
		LogHelper::set(stderr, false, true, false);
		const unsigned frames = ((rate * seconds + block - 1) / block) * block;
		std::vector<float> input(static_cast<size_t>(frames) * channels), output(input.size());
		for (unsigned frame = 0; frame < frames; ++frame)
			for (unsigned ch = 0; ch < channels; ++ch)
				input[frame * channels + ch] = static_cast<float>(0.1 * std::sin(2 * Pi * (997 + 211 * ch) * frame / rate)
					+ 0.025 * std::cos(2 * Pi * (3101 + 117 * ch) * frame / rate)
					+ (frame == 0 ? 0.25 : 0.0));

		writeImpulse(directory / L"impulse.wav", rate);
		std::ofstream csv(directory / L"measurements.csv");
		csv.exceptions(std::ios::badbit | std::ios::failbit);
		csv << "scenario,trial,sample_rate,channels,block_frames,frames,init_ms,processing_ms,"
		       "real_time_single_core_pct,max_abs_error,rms_error,tolerance,passed\n";
		csv << std::setprecision(12);
		bool allPassed = true;
		for (const auto& scenario : Scenarios)
		{
			const auto config = directory / (std::string(scenario.name) + ".txt");
			std::ofstream configFile(config);
			configFile.exceptions(std::ios::badbit | std::ios::failbit);
			configFile << scenario.config;
			configFile.close();

			const auto expected = reference(scenario.name, input, channels, rate);
			for (unsigned trial = 0; trial <= trials; ++trial)
			{
				std::fill(output.begin(), output.end(), std::numeric_limits<float>::quiet_NaN());
				const auto initStart = Clock::now();
				FilterEngine engine;
				engine.setDeviceInfo(false, true, L"Offline baseline", L"", L"", L"");
				engine.initialize(static_cast<float>(rate), channels, channels, channels, 0, block, config.wstring());
				const double initMs = milliseconds(Clock::now() - initStart);

				const auto processStart = Clock::now();
				for (unsigned frame = 0; frame < frames; frame += block)
					engine.process(output.data() + frame * channels, input.data() + frame * channels, block);
				const double processMs = milliseconds(Clock::now() - processStart);

				double maxError = 0, sumSquared = 0;
				for (size_t i = 0; i < output.size(); ++i)
				{
					const double error = std::abs(output[i] - expected[i]);
					if (!std::isfinite(error))
					{
						maxError = sumSquared = std::numeric_limits<double>::infinity();
						break;
					}
					maxError = std::max(maxError, error);
					sumSquared += error * error;
				}
				const bool passed = maxError <= Tolerance;
				allPassed = allPassed && passed;
				// Trial 0 is the warm-up. Retain it for diagnostics and exclude it from comparisons.
				csv << scenario.name << ',' << trial << ',' << rate << ',' << channels << ',' << block << ',' << frames
				    << ',' << initMs << ',' << processMs << ',' << (100 * processMs / (1000. * frames / rate))
				    << ',' << maxError << ',' << std::sqrt(sumSquared / output.size()) << ',' << Tolerance
				    << ',' << (passed ? "true" : "false") << '\n';
				csv.flush();
				std::cout << scenario.name << " trial " << trial << ": " << processMs
				          << " ms, max error = " << maxError << (passed ? " PASS" : " FAIL") << '\n';
			}
		}
		return allPassed ? 0 : 2;
	}
	catch (RegistryException& exception)
	{
		std::wcerr << L"Cannot read existing Equalizer APO ConfigPath: " << exception.getMessage() << L'\n';
		return 1;
	}
	catch (const std::exception& exception)
	{
		std::cerr << exception.what() << '\n';
		return 1;
	}
}
