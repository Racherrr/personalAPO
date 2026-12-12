#include "ResponsePlot.h"
#include "GraphRange.h"

#include <QJsonObject>
#include <QPainter>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QContextMenuEvent>
#include <QMenu>
#include <QPointer>
#include <QtMath>

#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <vector>
#include <utility>

ResponsePlot::ResponsePlot(QJsonArray filters, QWidget* parent, bool graphic)
    : QWidget(parent), filters_(std::move(filters)), graphic_(graphic)
{
    setMinimumHeight(180);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    shrink_.setSingleShot(true);
    shrink_.setInterval(220);
    connect(&shrink_, &QTimer::timeout, this, [this] {
        if (moving_ >= 0) return;
        range_ = pendingRange_;
        plottedArea_ = {};
        update();
    });
    setAccessibleName(graphic ? QStringLiteral("그래픽 EQ 목표 응답") : QStringLiteral("노드 주파수 응답, 48 kHz 기준"));
}

namespace
{
double curveGain(const std::vector<QPointF>& points, double hz)
{
    const auto it = std::lower_bound(points.begin(), points.end(), hz,
        [](const QPointF& point, double frequency) { return point.x() < frequency; });
    if (it == points.begin()) return it->y();
    if (it == points.end()) return points.back().y();
    const auto& previous = *(it - 1);
    const auto fraction = std::log(hz / previous.x()) / std::log(it->x() / previous.x());
    return previous.y() + fraction * (it->y() - previous.y());
}
}

double ResponsePlot::automaticRange(double maxGain, double positivePeak, double baseline)
{
    return ui::responseGainRange(maxGain, positivePeak, baseline);
}

void ResponsePlot::setAutomaticRange(double required)
{
    pendingRange_ = required;
    if (moving_ >= 0) return;
    if (required >= range_)
    {
        shrink_.stop();
        if (range_ == required) return;
        range_ = required;
        plottedArea_ = {};
    }
    else if (!shrink_.isActive()) shrink_.start();
}

void ResponsePlot::setComparison(QList<Curve> curves, double editableGain, double preamp, bool difference, bool clipping)
{
    curves_ = std::move(curves);
    comparisonDirty_ = true;
    comparisonGain_ = editableGain;
    comparisonPreamp_ = preamp;
    difference_ = difference;
    clipping_ = clipping;
    comparison_ = true;
    update();
}

void ResponsePlot::setResponseEnabled(bool enabled)
{
    if (responseEnabled_ == enabled) return;
    responseEnabled_ = enabled;
    plottedColumns_ = 0;
    update();
}

void ResponsePlot::setSampleRate(int rate)
{
    if (rate == responseRate_) return;
    responseRate_ = rate;
    plottedColumns_ = 0;
    update();
}

void ResponsePlot::setSelectedHandle(int row)
{
    if (selected_ == row) return;
    selected_ = row;
    update();
}

void ResponsePlot::setSpectrum(int sampleRate, std::vector<float> bins)
{
    if (sampleRate <= 40 || bins.size() < 2)
    {
        if (spectrum_.empty()) return;
        spectrum_.clear();
        spectrumRate_ = 0;
        spectrumBinCount_ = 0;
        spectrumClock_.invalidate();
        update();
        return;
    }
    // Integrate interpolated FFT power across a 1/24-octave band. This avoids
    // repeated-bin stair steps at low frequencies and isolated pixel peaks.
    constexpr int points = 960;
    constexpr double floorDb = -90.;
    // Band edges depend only on sample rate and FFT size. Reuse the grid and work buffers.
    const bool reset = spectrumRate_ != sampleRate || spectrumBinCount_ != bins.size() ||
        spectrum_.size() != points || !spectrumClock_.isValid();
    if (reset)
    {
        spectrum_.assign(points, static_cast<float>(floorDb));
        spectrumBands_.resize(points);
        spectrumPower_.resize(bins.size());
        spectrumIntegral_.resize(bins.size());
        const double binHz = static_cast<double>(sampleRate) / (2 * (bins.size() - 1));
        const double high = std::min(20000., sampleRate / 2.);
        const double halfBand = std::exp2(1. / 48.);
        for (int i = 0; i < points; ++i)
        {
            const double hz = 20 * std::pow(high / 20., static_cast<double>(i) / (points - 1));
            spectrumBands_[i] = {hz / halfBand / binHz,
                std::min(hz * halfBand / binHz, static_cast<double>(bins.size() - 1))};
        }
    }
    auto& power = spectrumPower_;
    auto& integral = spectrumIntegral_;
    integral[0] = 0.;
    for (size_t i = 0; i < bins.size(); ++i)
    {
        power[i] = std::pow(10., std::clamp(std::isfinite(bins[i]) ? static_cast<double>(bins[i]) : -120., -120., 60.) / 10.);
        if (i) integral[i] = integral[i - 1] + (power[i - 1] + power[i]) * .5;
    }
    const auto accumulated = [&](double position) {
        position = std::clamp(position, 0., static_cast<double>(power.size() - 1));
        const auto index = static_cast<size_t>(position);
        if (index + 1 == power.size()) return integral.back();
        const double fraction = position - index;
        return integral[index] + fraction * (power[index] + .5 * fraction * (power[index + 1] - power[index]));
    };
    const double elapsed = reset ? .016 : std::clamp(spectrumClock_.nsecsElapsed() * 1e-9, .001, .5);
    spectrumClock_.start();
    spectrumRate_ = sampleRate;
    spectrumBinCount_ = bins.size();
    const double attack = 1 - std::exp(-elapsed / .030);
    const double release = 1 - std::exp(-elapsed / .200);
    for (int i = 0; i < points; ++i)
    {
        const auto [lo, hi] = spectrumBands_[i];
        const double mean = (accumulated(hi) - accumulated(lo)) / std::max(hi - lo, 1e-9);
        const double target = std::clamp(10 * std::log10(std::max(mean, 1e-12)), floorDb, 0.);
        auto& value = spectrum_[i];
        value = static_cast<float>(reset ? target : value + (target > value ? attack : release) * (target - value));
        if (target == floorDb && value < floorDb + .1) value = static_cast<float>(floorDb);
    }
    update();
}

void ResponsePlot::paintSpectrum(QPainter& painter, const QRectF& plot) const
{
    if (spectrumRate_ <= 0 || spectrum_.size() < 2) return;
    const double span = std::log10(std::min(20000., spectrumRate_ / 2.) / 20.) / 3.;
    QPainterPath outline;
    for (size_t i = 0; i < spectrum_.size(); ++i)
    {
        const double x = plot.left() + plot.width() * span * i / (spectrum_.size() - 1);
        const double height = std::clamp((spectrum_[i] + 90.) / 90., 0., 1.) * plot.height();
        const QPointF point(x, plot.bottom() - height);
        if (i == 0) outline.moveTo(point);
        else outline.lineTo(point);
    }
    QPainterPath path(outline);
    path.lineTo(outline.currentPosition().x(), plot.bottom());
    path.lineTo(plot.bottomLeft());
    path.closeSubpath();
    QLinearGradient fill(plot.topLeft(), plot.bottomLeft());
    auto topColor = palette().color(QPalette::Text);
    topColor.setAlpha(105);
    auto bottomColor = topColor;
    bottomColor.setAlpha(35);
    fill.setColorAt(0.0, topColor);
    fill.setColorAt(1.0, bottomColor);
    painter.fillPath(path, fill);
    auto lineColor = palette().color(QPalette::Text);
    lineColor.setAlpha(135);
    painter.setPen(QPen(lineColor, 1.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPath(outline);

}

void ResponsePlot::paintComparison(QPainter& painter, const QRectF& plot) const
{
    painter.setClipRect(plot);
    if (showComparisonRegions(curves_.size()) && (difference_ || clipping_) &&
        !curves_[0].points.empty() && !curves_[1].points.empty())
    {
        const auto& a = curves_[0];
        const auto& b = curves_[1];
        std::vector<double> frequencies;
        const auto last = std::min(a.points.back().x(), b.points.back().x());
        for (const auto& curve : curves_)
            for (const auto& point : curve.points)
                if (point.x() <= last) frequencies.push_back(point.x());
        std::sort(frequencies.begin(), frequencies.end());
        // Trace each continuous band once instead of adding a closed polygon per sample.
        struct Band
        {
            QPainterPath path;
            QPolygonF lower;
            void finish()
            {
                if (lower.isEmpty()) return;
                for (auto it = lower.crbegin(); it != lower.crend(); ++it) path.lineTo(*it);
                path.closeSubpath();
                lower.clear();
            }
        };
        Band areas[2], clipping;
        const auto addBetween = [](Band& band, double x0, double x1, double a0, double a1, double b0, double b1) {
            if (x1 <= x0) return;
            if (!band.lower.isEmpty() && band.lower.last().x() != x0) band.finish();
            if (band.lower.isEmpty())
            {
                band.path.moveTo(x0, a0);
                band.lower.append(QPointF(x0, b0));
            }
            band.path.lineTo(x1, a1);
            band.lower.append(QPointF(x1, b1));
        };
        for (size_t i = 1; i < frequencies.size(); ++i)
        {
            const auto f0 = frequencies[i - 1], f1 = frequencies[i];
            if (f0 == f1) continue;
            const auto x0 = location(f0, 0).x(), x1 = location(f1, 0).x();
            const auto a0 = location(f0, curveGain(a.points, f0)).y(), a1 = location(f1, curveGain(a.points, f1)).y();
            const auto b0 = location(f0, curveGain(b.points, f0)).y(), b1 = location(f1, curveGain(b.points, f1)).y();
            const auto crossing = [&](double p0, double p1, double q0, double q1) {
                return (q0 - p0) / ((p1 - p0) - (q1 - q0));
            };
            const auto lerp = [](double l, double r, double t) { return l + (r - l) * t; };
            if (difference_)
            {
                if ((a0 <= b0) == (a1 <= b1))
                    addBetween(areas[a0 <= b0 ? 0 : 1], x0, x1, a0, a1, b0, b1);
                else
                {
                    const auto t = crossing(a0, a1, b0, b1);
                    const auto mid = lerp(a0, a1, t), x = lerp(x0, x1, t);
                    addBetween(areas[a0 <= b0 ? 0 : 1], x0, x, a0, mid, b0, mid);
                    addBetween(areas[a1 <= b1 ? 0 : 1], x, x1, mid, a1, mid, b1);
                }
            }
            const auto zero = plot.center().y();
            if (clipping_)
            {
                const auto top0 = std::min(a0, b0), top1 = std::min(a1, b1);
                const auto clip = [&](double left, double right, double y0, double y1) {
                    if (y0 >= zero && y1 >= zero) return;
                    if (y0 > zero) left = lerp(left, right, crossing(y0, y1, zero, zero));
                    else if (y1 > zero) right = lerp(left, right, crossing(y0, y1, zero, zero));
                    addBetween(clipping, left, right, std::min(y0, zero), std::min(y1, zero), zero, zero);
                };
                if ((a0 <= b0) != (a1 <= b1))
                {
                    const auto t = crossing(a0, a1, b0, b1);
                    const auto mid = lerp(a0, a1, t), x = lerp(x0, x1, t);
                    clip(x0, x, top0, mid);
                    clip(x, x1, mid, top1);
                }
                else clip(x0, x1, top0, top1);
            }
        }
        for (int i = 0; i < 2; ++i)
        {
            auto color = curves_[i].color;
            color.setAlpha(25);
            areas[i].finish();
            painter.fillPath(areas[i].path, color);
        }
        clipping.finish();
        painter.fillPath(clipping.path, QColor(191, 76, 62, 38));
    }
    for (bool selected : {false, true})
        for (const auto& curve : curves_)
        {
            if (curve.selected != selected || curve.points.empty()) continue;
            QPainterPath path(location(curve.points.front().x(), curve.points.front().y()));
            for (size_t i = 1; i < curve.points.size(); ++i) path.lineTo(location(curve.points[i].x(), curve.points[i].y()));
            painter.setPen(QPen(curve.color, selected ? 2.6 : 1.45));
            painter.drawPath(path);
        }
}

void ResponsePlot::rebuildCurves(const QRectF& plot, int columns)
{
    const bool dataChanged = plottedColumns_ != columns || plottedFilters_ != filters_;
    if (dataChanged)
    {
        calculator_.rebuild(filters_, columns, graphic_, responseRate_);
        plottedColumns_ = columns;
        plottedFilters_ = filters_;
    }

    if (dataChanged || comparisonDirty_ || plottedArea_ != plot || (moving_ < 0 && pendingRange_ > range_))
    {
        double maximumGain = comparisonGain_, peak = 0;
        for (const auto& point : calculator_.handles()) maximumGain = std::max(maximumGain, std::abs(point.y()));
        if (comparison_)
        {
            for (const auto& curve : curves_)
                for (const auto& point : curve.points) if (std::isfinite(point.y())) peak = std::max(peak, point.y());
        }
        else if (responseEnabled_)
            for (const auto& point : calculator_.combined()) if (std::isfinite(point.y())) peak = std::max(peak, point.y());
        setAutomaticRange(automaticRange(maximumGain, peak, comparisonPreamp_));

    }

    const auto project = [this](const std::vector<QPointF>& points) {
        QPainterPath path;
        if (points.empty()) return path;
        path.reserve(static_cast<int>(points.size()));
        path.moveTo(location(points.front().x(), points.front().y()));
        for (auto point = points.begin() + 1; point != points.end(); ++point)
            path.lineTo(location(point->x(), point->y()));
        return path;
    };

    const bool geometryChanged = plottedArea_ != plot;
    if (dataChanged || geometryChanged)
    {
        responseCurve_ = responseEnabled_ ? project(calculator_.combined()) :
            project({QPointF(20, 0), QPointF(20000, 0)});
        handles_.clear();
        for (const auto& handle : calculator_.handles())
            handles_.append(location(handle.x(), handle.y()));
        plottedArea_ = plot;
    }
    if (dataChanged || selected_ != plottedSelection_)
    {
        selectedResponse_ = responseEnabled_ && selected_ >= 0 && selected_ < filters_.size() &&
            filters_.at(selected_).toObject().value("enabled").toBool(true) ? calculator_.selected(selected_) : std::vector<QPointF>{};
        plottedSelection_ = selected_;
        selectedCurve_ = project(selectedResponse_);
    }
    else if (geometryChanged)
        selectedCurve_ = project(selectedResponse_);
}

void ResponsePlot::paintEvent(QPaintEvent*)
{
    const auto plot = axes();
    if (plot.width() <= 0 || plot.height() <= 0) return;
    const int columns = qMax(200, qCeil(plot.width() * devicePixelRatioF()));
    rebuildCurves(plot, columns);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(palette().color(QPalette::AlternateBase));
    if (comparison_) painter.drawRect(plot);
    else painter.drawRoundedRect(plot, 6, 6);
    painter.setBrush(Qt::NoBrush);
    auto grid = palette().color(QPalette::Mid);
    grid.setAlpha(120);
    const auto axisLabel = palette().color(QPalette::PlaceholderText);
    const auto x = [&](double hz) { return location(hz, 0).x(); };
    const auto y = [&](double db) { return location(20, db).y(); };
    for (int hz : {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000})
    {
        painter.setPen(grid);
        painter.drawLine(QPointF(x(hz), plot.top()), QPointF(x(hz), plot.bottom()));
        painter.setPen(axisLabel);
        painter.drawText(QRectF(x(hz) - 22, plot.bottom() + 1, 44, 22), Qt::AlignCenter,
            hz >= 1000 ? QString::number(hz / 1000) + "k" : QString::number(hz));
    }
    int step = 1;
    const double target = range_ / 5;
    while (step * 10 < target) step *= 10;
    for (const int multiplier : {1, 2, 3, 5, 6, 10})
        if (step * multiplier >= target) { step *= multiplier; break; }
    const int bound = static_cast<int>(range_ / step) * step;
    for (int db = -bound; db <= bound; db += step)
    {
        auto lineColor = palette().color(db == 0 ? QPalette::Text : QPalette::Mid);
        lineColor.setAlpha(db == 0 ? 150 : 110);
        painter.setPen(QPen(lineColor, 1, db == 0 ? Qt::SolidLine : Qt::DotLine));
        painter.drawLine(QPointF(plot.left(), y(db)), QPointF(plot.right(), y(db)));
        painter.setPen(axisLabel);
        painter.drawText(QRectF(0, y(db) - 10, plot.left() - 6, 20), Qt::AlignVCenter | Qt::AlignRight,
            db == 0 ? QStringLiteral("0 dB") : QString::number(db));
    }

    painter.save();
    painter.setClipRect(plot);
    paintSpectrum(painter, plot);
    if (!selectedCurve_.isEmpty())
    {
        QPainterPath selFill(selectedCurve_);
        selFill.lineTo(plot.right(), plot.center().y());
        selFill.lineTo(plot.left(), plot.center().y());
        selFill.closeSubpath();
        auto selTint = palette().color(QPalette::Accent);
        selTint.setAlpha(28);
        painter.fillPath(selFill, selTint);
    }
    painter.setPen(QPen(palette().color(QPalette::Accent), 2.35));
    if (comparison_)
    {
        if (comparisonDirty_ || comparisonArea_ != plot || comparisonLayerRange_ != range_ ||
            comparisonLayer_.devicePixelRatio() != devicePixelRatioF())
        {
            comparisonLayer_ = QPixmap(size() * devicePixelRatioF());
            comparisonLayer_.setDevicePixelRatio(devicePixelRatioF());
            comparisonLayer_.fill(Qt::transparent);
            QPainter layer(&comparisonLayer_);
            layer.setRenderHint(QPainter::Antialiasing);
            paintComparison(layer, plot);
            comparisonArea_ = plot;
            comparisonLayerRange_ = range_;
            comparisonDirty_ = false;
        }
        painter.drawPixmap(0, 0, comparisonLayer_);
    }
    else
    {
        if (responseEnabled_ && !responseCurve_.isEmpty())
        {
            QPainterPath fillCurve(responseCurve_);
            fillCurve.lineTo(plot.right(), plot.center().y());
            fillCurve.lineTo(plot.left(), plot.center().y());
            fillCurve.closeSubpath();
            auto fillTint = palette().color(QPalette::Accent);
            fillTint.setAlpha(24);
            painter.fillPath(fillCurve, fillTint);
        }
        painter.drawPath(responseCurve_);
    }
    if (!selectedCurve_.isEmpty())
    {
        auto outline = palette().color(QPalette::Text);
        outline.setAlpha(155);
        painter.setPen(QPen(outline, 1.3, Qt::DashLine));
        painter.drawPath(selectedCurve_);
    }
    painter.restore();
    if (spectrumRate_ > 0 && !spectrum_.empty())
    {
        // The spectrum uses an absolute dBFS scale, independent of the EQ gain range.
        auto ink = palette().color(QPalette::Text);
        ink.setAlpha(175);
        painter.setPen(ink);
        const int labelHeight = painter.fontMetrics().height();
        const double left = plot.right() + 8;
        const double width = rect().right() - left - 3;
        painter.drawText(QRectF(left, 0, width, labelHeight), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("dBFS"));
        const int step = plot.height() >= 6 * (labelHeight + 4) ? 15 : 30;
        for (int db = 0; db >= -90; db -= step)
        {
            const double y = plot.top() - db * plot.height() / 90.;
            painter.drawLine(QPointF(plot.right(), y), QPointF(plot.right() + 4, y));
            painter.drawText(QRectF(left, y - labelHeight / 2., width, labelHeight),
                Qt::AlignLeft | Qt::AlignVCenter, QString::number(db));
        }
    }
    for (int row = 0; row < filters_.size(); ++row)
    {
        const auto filter = filters_.at(row).toObject();
        const bool active = responseEnabled_ && filter.value("enabled").toBool(true);
        const bool selected = row == selected_;
        const auto ink = palette().color(active ? QPalette::Accent : QPalette::Text);
        const auto point = handles_.at(row);
        if (plot.contains(point))
        {
            const double radius = graphic_ ? 5 : 9;
            if (selected && !graphic_)
            {
                auto halo = ink;
                halo.setAlpha(75);
                painter.setPen(QPen(halo, 2.0));
                painter.setBrush(Qt::NoBrush);
                painter.drawEllipse(point, radius + 3.5, radius + 3.5);
            }
            painter.setPen(QPen(ink, selected ? 2 : 1.5, active ? Qt::SolidLine : Qt::DashLine));
            painter.setBrush(selected ? ink : palette().color(QPalette::Base));
            painter.drawEllipse(point, radius, radius);
            if (!graphic_)
            {
                auto font = painter.font();
                font.setPixelSize(10);
                font.setWeight(QFont::DemiBold);
                painter.setFont(font);
                painter.setPen(selected ? palette().color(QPalette::HighlightedText) : ink);
                painter.drawText(QRectF(point.x() - 12, point.y() - 9, 24, 18), Qt::AlignCenter, QString::number(row + 1));
            }
        }
    }
}

QRectF ResponsePlot::axes() const
{
    return moving_ >= 0 ? dragAxes_ : QRectF(rect().adjusted(42, comparison_ ? 24 : 14, comparison_ ? -48 : -24, -23));
}

QPointF ResponsePlot::location(double hz, double db) const
{
    const auto plot = axes();
    return {plot.left() + plot.width() * std::log10(std::max(hz, .000001) / 20) / 3,
        plot.center().y() - db * plot.height() / (2 * range_)};
}

QPointF ResponsePlot::values(QPointF at) const
{
    const auto plot = axes();
    if (plot.width() <= 0 || plot.height() <= 0) return {20, 0};
    const double x = (at.x() - plot.left()) / plot.width();
    const double db = 2 * range_ * (plot.center().y() - at.y()) / plot.height();
    return {20 * std::pow(1000.0, x), db};
}

int ResponsePlot::hit(QPointF at) const
{
    double closest = 12;
    int result = -1;
    for (int i = 0; i < qMin(handles_.size(), filters_.size()); ++i)
    {
        const auto point = handles_.at(i);
        if (!axes().contains(point)) continue;
        const auto distance = QLineF(point, at).length();
        if (distance < closest) { closest = distance; result = i; }
    }
    return result;
}

void ResponsePlot::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) return;
    setFocus(Qt::MouseFocusReason);
    selected_ = hit(event->position());
    if (handleSelected) handleSelected(selected_);
    update();
    if (selected_ < 0 || !pointMoved) return;
    dragAxes_ = axes();
    shrink_.stop();
    moving_ = selected_;
    dragLast_ = event->position();
    dragTravel_ = {};
    const auto filter = filters_.at(moving_).toObject();
    original_ = {filter.value("hz").toDouble(1000), filter.value("gain").toDouble()};
}

void ResponsePlot::mouseMoveEvent(QMouseEvent* event)
{
    if (moving_ < 0)
    {
        const int row = hit(event->position());
        const auto point = row < 0 ? QJsonObject{} : filters_.at(row).toObject();
        if (comparison_)
        {
            QStringList lines;
            if (axes().contains(event->position()))
            {
                const double hz = values(event->position()).x();
                lines.append(QStringLiteral("%1 Hz").arg(hz, 0, 'f', 2));
                for (const auto& curve : curves_)
                    if (!curve.points.empty() && hz <= curve.points.back().x()) lines.append(QStringLiteral("%1 · %2 dB").arg(curve.name).arg(curveGain(curve.points, hz), 0, 'f', 2));
                if (curves_.size() == 2 && !curves_[0].points.empty() && !curves_[1].points.empty() && hz <= std::min(curves_[0].points.back().x(), curves_[1].points.back().x()))
                    lines.append(QStringLiteral("Δ %1 dB").arg(curveGain(curves_[0].points, hz) - curveGain(curves_[1].points, hz), 0, 'f', 2));
            }
            setToolTip(lines.join(u'\n'));
            return;
        }
        const auto text = row < 0 ? QString{} :
            QStringLiteral("%1 Hz · %2 dB").arg(point.value("hz").toDouble(), 0, 'f', 2)
                .arg(point.value("gain").toDouble(), 0, 'f', 2);
        if (toolTip() != text) setToolTip(text);
        return;
    }
    if (moving_ >= filters_.size()) return;
    const auto delta = event->position() - dragLast_;
    dragLast_ = event->position();
    const bool variableGain = graphic_ || filters_.at(moving_).toObject().value("type").toInt(5) >= 5;
    auto point = location(original_.x(), variableGain ? original_.y() : 0);
    const qreal factor = event->modifiers() & Qt::ShiftModifier ? 0.2 : 1;
    dragTravel_ += delta * factor;
    auto draft = values(point + dragTravel_);
    draft.setX(std::clamp(draft.x(), .01, comparison_ ? std::min(23999.99, responseRate_ * .49999) : 99999.99));
    if (!variableGain) draft.setY(original_.y());
    auto filter = filters_.at(moving_).toObject();
    filter["hz"] = draft.x();
    filter["gain"] = draft.y();
    filters_.replace(moving_, filter);
    if (pointMoved) pointMoved(moving_, draft.x(), draft.y());
    update();
}

void ResponsePlot::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !axes().contains(event->position())) return;
    const auto row = hit(event->position());
    if (row >= 0)
    {
        if (pointEdited) pointEdited(row);
    }
    else if (pointAdded)
    {
        const auto point = values(event->position());
        pointAdded(point.x(), point.y());
    }
}

void ResponsePlot::mouseReleaseEvent(QMouseEvent* event)
{
    if (moving_ < 0 || event->button() != Qt::LeftButton || !pointMoved) return;
    if (event->position() != dragLast_) mouseMoveEvent(event);
    moving_ = -1;
    setAutomaticRange(pendingRange_);
    plottedArea_ = {};
    if (gestureFinished) gestureFinished();
    update();
}

void ResponsePlot::keyPressEvent(QKeyEvent* event)
{
    if (keyAction && keyAction(event)) return;
    if (event->key() == Qt::Key_Delete && !event->isAutoRepeat() && event->modifiers() == Qt::NoModifier && selected_ >= 0 && pointDeleted) pointDeleted(selected_);
    else QWidget::keyPressEvent(event);
}

void ResponsePlot::contextMenuEvent(QContextMenuEvent* event)
{
    const auto row = hit(event->pos());
    if (row < 0) return;
    selected_ = row;
    update();
    QMenu menu;
    auto* edit = pointEdited ? menu.addAction(QStringLiteral("수치 편집")) : nullptr;
    auto* remove = pointDeleted ? menu.addAction(QStringLiteral("삭제")) : nullptr;
    const QPointer<ResponsePlot> guard(this);
    const auto action = menu.exec(event->globalPos());
    if (!guard || !isVisible()) return;
    if (action && action == edit) pointEdited(row);
    else if (action && action == remove) pointDeleted(row);
}
