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
    if (spectrum_.empty() && bins.empty()) return;
    spectrumRate_ = sampleRate;
    spectrum_ = std::move(bins);
    update();
}

void ResponsePlot::paintSpectrum(QPainter& painter, const QRectF& plot) const
{
    if (spectrumRate_ <= 0 || spectrum_.size() < 2) return;
    QPainterPath path;
    path.moveTo(plot.bottomLeft());
    const auto bins = static_cast<double>(2 * (spectrum_.size() - 1));
    const auto width = std::max(1, static_cast<int>(plot.width()));
    size_t previous = 1;
    for (int x = 0; x <= width; ++x)
    {
        const auto frequency = 20 * std::pow(1000., static_cast<double>(x) / width);
        const auto end = static_cast<size_t>(frequency * bins / spectrumRate_) + 1;
        if (end > spectrum_.size()) break;
        auto gain = spectrum_[end - 1];
        for (; previous < end; ++previous) gain = std::max(gain, spectrum_[previous]);
        const auto height = std::clamp((gain + 90.) / 90., 0., 1.) * plot.height();
        path.lineTo(plot.left() + x, plot.bottom() - height);
    }
    const double right = path.currentPosition().x();
    path.lineTo(right, plot.bottom());
    path.closeSubpath();
    painter.fillPath(path, QColor(117, 117, 117, 86));
    painter.setPen(palette().color(QPalette::Text));
    painter.drawText(plot.adjusted(0, 4, -6, 0), Qt::AlignRight | Qt::AlignTop, QStringLiteral("dBFS  0"));
    painter.drawText(plot.adjusted(0, 0, -6, -4), Qt::AlignRight | Qt::AlignBottom, QStringLiteral("−90"));
}

void ResponsePlot::paintComparison(QPainter& painter, const QRectF& plot) const
{
    painter.setClipRect(plot);
    if (showComparisonRegions(curves_.size()) && (difference_ || clipping_))
    {
        const auto& a = curves_[0];
        const auto& b = curves_[1];
        std::vector<double> frequencies;
        const auto last = std::min(a.points.back().x(), b.points.back().x());
        for (const auto& curve : curves_)
            for (const auto& point : curve.points)
                if (point.x() <= last) frequencies.push_back(point.x());
        std::sort(frequencies.begin(), frequencies.end());
        QPainterPath areas[2], clipping;
        const auto addRegion = [](QPainterPath& path, double x0, double x1, double a0, double a1, double b0, double b1) {
            path.addPolygon(QPolygonF{QPointF(x0, a0), QPointF(x1, a1), QPointF(x1, b1), QPointF(x0, b0)});
            path.closeSubpath();
        };
        const auto addBetween = [&](QPainterPath& path, double x0, double x1, double a0, double a1, double b0, double b1) {
            if (x1 > x0) addRegion(path, x0, x1, a0, a1, b0, b1);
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
            painter.fillPath(areas[i], color);
        }
        painter.fillPath(clipping, QColor(191, 76, 62, 38));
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
    painter.setPen(palette().color(QPalette::Text));
    painter.drawText(QPointF(5, plot.top() + 1), QStringLiteral("dB"));
    const auto grid = palette().color(QPalette::Mid);
    const auto axisLabel = palette().color(QPalette::Disabled, QPalette::Text);
    const auto x = [&](double hz) { return location(hz, 0).x(); };
    const auto y = [&](double db) { return location(20, db).y(); };
    for (int hz : {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000})
    {
        painter.setPen(grid);
        painter.drawLine(QPointF(x(hz), plot.top()), QPointF(x(hz), plot.bottom()));
        painter.setPen(axisLabel);
        painter.drawText(QPointF(x(hz) - 13, plot.bottom() + 18),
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
        painter.setPen(QPen(palette().color(db == 0 ? QPalette::Text : QPalette::Mid), 1,
            db == 0 ? Qt::SolidLine : Qt::DotLine));
        painter.drawLine(QPointF(plot.left(), y(db)), QPointF(plot.right(), y(db)));
        painter.setPen(axisLabel);
        painter.drawText(QPointF(4, y(db) + 4), QString::number(db));
    }

    painter.save();
    painter.setClipRect(plot);
    paintSpectrum(painter, plot);
    painter.setPen(QPen(palette().color(QPalette::Accent), 2.25));
    if (comparison_)
    {
        if (comparisonDirty_ || comparisonArea_ != plot || comparisonLayerRange_ != range_)
        {
            comparisonLayer_ = QPicture{};
            QPainter layer(&comparisonLayer_);
            paintComparison(layer, plot);
            comparisonArea_ = plot;
            comparisonLayerRange_ = range_;
            comparisonDirty_ = false;
        }
        painter.drawPicture(0, 0, comparisonLayer_);
    }
    else painter.drawPath(responseCurve_);
    if (!selectedCurve_.isEmpty())
    {
        painter.setPen(QPen(palette().color(QPalette::Text), 1.2, Qt::DashLine));
        painter.drawPath(selectedCurve_);
    }
    painter.restore();
    for (int row = 0; row < filters_.size(); ++row)
    {
        const auto filter = filters_.at(row).toObject();
        const bool active = responseEnabled_ && filter.value("enabled").toBool(true);
        const bool selected = row == selected_;
        const auto ink = palette().color(active ? QPalette::Accent : QPalette::Text);
        painter.setPen(QPen(ink, selected ? 2 : 1.5, active ? Qt::SolidLine : Qt::DashLine));
        painter.setBrush(selected ? ink : palette().color(QPalette::Base));
        const auto point = handles_.at(row);
        if (plot.contains(point))
        {
            const double radius = graphic_ ? 5 : 9;
            painter.drawEllipse(point, radius, radius);
            if (!graphic_)
            {
                auto font = painter.font();
                font.setPixelSize(10);
                painter.setFont(font);
                painter.setPen(selected ? palette().color(QPalette::HighlightedText) : ink);
                painter.drawText(QRectF(point.x() - 12, point.y() - 9, 24, 18), Qt::AlignCenter, QString::number(row + 1));
            }
        }
    }
}

QRectF ResponsePlot::axes() const
{
    return moving_ >= 0 ? dragAxes_ : QRectF(rect().adjusted(42, 14, -24, -23));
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
