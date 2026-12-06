#pragma once
#include "../filters/BiQuad.h"
#include <QJsonArray>
#include <QPointF>
#include <vector>

namespace ui
{
// Numerical preview at 48 kHz. Points contain frequency in Hz and unclipped gain in dB.
class ResponseCalculator
{
public:
    void rebuild(const QJsonArray& filters, int columns, bool graphic);
    const std::vector<QPointF>& combined() const { return combined_; }
    const std::vector<QPointF>& handles() const { return handles_; }
    std::vector<QPointF> selected(int row);
    double gainAt(double frequency);
    bool valid() const { return valid_; }
    static constexpr double sampleRate = 48000;

private:
    bool valid_{true};
    std::vector<BiQuad> sections_;
    std::vector<bool> enabled_;
    std::vector<int> sectionByRow_;
    std::vector<double> frequencies_;
    std::vector<QPointF> combined_, handles_;
};
}
