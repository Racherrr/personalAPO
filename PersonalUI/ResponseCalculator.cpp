#include "ResponseCalculator.h"
#include "../helpers/GainIterator.h"
#include <QJsonObject>
#include <algorithm>
#include <cmath>

namespace ui
{
namespace
{
constexpr double sampleRate = ResponseCalculator::sampleRate;

double sectionGain(BiQuad& section, double hz)
{
    auto db = section.gainAt(hz, sampleRate);
    if (!std::isfinite(db))
    {
        // At an exact transfer-function zero the dB response has no finite value.
        db = section.gainAt(hz * (1 + 1e-5), sampleRate);
        if (!std::isfinite(db)) db = -160;
    }
    return db;
}
}

void ResponseCalculator::rebuild(const QJsonArray& filters, int columns, bool graphic)
{
    std::vector<FilterNode> points;
    valid_ = true;
    columns = std::max(1, columns);
    sections_.clear();
    enabled_.clear();
    frequencies_.clear();
    sectionByRow_.assign(static_cast<size_t>(filters.size()), -1);
    combined_.clear();
    handles_.clear();
    const auto addFrequency = [&](double hz) {
        if (std::isfinite(hz) && hz >= 20 && hz <= 20000) frequencies_.push_back(hz);
    };
    for (int row = 0; row < filters.size(); ++row)
    {
        const auto filter = filters.at(row).toObject();
        if (graphic)
        {
            const double hz = filter.value("hz").toDouble();
            addFrequency(hz);
            if (hz >= 20 && hz <= 20000 && (points.empty() || hz > points.back().freq))
                points.emplace_back(hz, filter.value("gain").toDouble());
            continue;
        }
        const auto type = filter.value("type").toInt(BiQuad::PEAKING);
        if (type < BiQuad::LOW_PASS || type > BiQuad::HIGH_SHELF) continue;
        const auto command = filter.value("editorParameters").toString();
        const bool shelf = type == BiQuad::LOW_SHELF || type == BiQuad::HIGH_SHELF;
        auto width = filter.value("q").toDouble(1);
        bool isBandwidthOrSlope = false;
        bool corner = false;
        if (command.isEmpty() && shelf) corner = true;
        if (!command.isEmpty())
        {
            const auto mode = command.section(' ', 1, 1);
            isBandwidthOrSlope = command.contains(" BW Oct ");
            if (shelf)
            {
                const bool explicitQ = command.contains(" Q ");
                const bool explicitSlope = command.section(" Fc ", 0, 0).endsWith(" dB");
                isBandwidthOrSlope = !explicitQ;
                if (explicitSlope) width /= 12.0;
                else if (!explicitQ) width = 0.9;
                corner = (explicitQ || explicitSlope) && !mode.endsWith('C');
            }
            else if (!isBandwidthOrSlope && !command.contains(" Q "))
                width = type == BiQuad::NOTCH ? 30.0 : std::sqrt(0.5);
        }
        auto frequency = filter.value("hz").toDouble(1000);
        const auto gain = filter.value("gain").toDouble();
        // The native shelf labels can describe the corner rather than the BiQuad center.
        if (corner && width > 0)
        {
            const auto a = std::pow(10.0, gain / 40);
            const auto slope = isBandwidthOrSlope ? width :
                1.0 / ((1.0 / (width * width) - 2.0) / (a + 1.0 / a) + 1.0);
            const auto adjustment = std::pow(10.0, std::abs(gain) / 80.0 / slope);
            frequency = type == BiQuad::LOW_SHELF ? frequency * adjustment : frequency / adjustment;
        }
        if (!std::isfinite(frequency) || !std::isfinite(width) || frequency <= 0 || frequency >= sampleRate / 2 || width <= 0)
        {
            valid_ &= !filter.value("enabled").toBool(true);
            continue;
        }
        addFrequency(frequency);
        // Sample around each resonance as well as across the visible pixel grid.
        const double span = isBandwidthOrSlope && !shelf ? width * std::log(2.0) :
            1.0 / (isBandwidthOrSlope ? 1.0 : width);
        for (const double offset : {-2., -1., -.5, -.25, -.125, .125, .25, .5, 1., 2.})
            addFrequency(frequency * std::exp(span * offset));
        sectionByRow_[row] = static_cast<int>(sections_.size());
        enabled_.push_back(filter.value("enabled").toBool(true));
        sections_.emplace_back(static_cast<BiQuad::Type>(type),
            gain, frequency, sampleRate, width, isBandwidthOrSlope);
    }

    for (int i = 0; i <= columns; ++i)
        frequencies_.push_back(20 * std::pow(1000.0, static_cast<double>(i) / columns));
    std::sort(frequencies_.begin(), frequencies_.end());
    frequencies_.erase(std::unique(frequencies_.begin(), frequencies_.end()), frequencies_.end());
    GainIterator graphicCurve(points);
    combined_.reserve(frequencies_.size());
    for (const auto hz : frequencies_)
        combined_.emplace_back(hz, graphic ? graphicCurve.gainAt(hz) : gainAt(hz));

    handles_.reserve(static_cast<size_t>(filters.size()));
    for (const auto& entry : filters)
    {
        const auto filter = entry.toObject();
        const auto hz = filter.value("hz").toDouble(1000);
        const bool active = !graphic && filter.value("enabled").toBool(true);
        const double ownGain = filter.value("type").toInt(5) >= 5 ? filter.value("gain").toDouble() : 0;
        handles_.emplace_back(hz, active ? gainAt(hz) : ownGain);
    }
}

double ResponseCalculator::gainAt(double frequency)
{
    double gain = 0;
    for (size_t index = 0; index < sections_.size(); ++index)
        if (enabled_[index]) gain += sectionGain(sections_[index], frequency);
    return gain;
}

std::vector<QPointF> ResponseCalculator::selected(int row)
{
    if (row < 0 || static_cast<size_t>(row) >= sectionByRow_.size() || sectionByRow_[row] < 0)
        return {};
    auto& section = sections_[sectionByRow_[row]];
    std::vector<QPointF> result;
    result.reserve(frequencies_.size());
    for (const auto hz : frequencies_) result.emplace_back(hz, sectionGain(section, hz));
    return result;
}
}
