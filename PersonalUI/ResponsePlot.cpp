#include "ResponsePlot.h"
#include <cfloat>
#include "../filters/BiQuad.h"
#include "../helpers/GainIterator.h"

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
    setAccessibleName(graphic ? QStringLiteral("그래픽 EQ 목표 응답") : QStringLiteral("노드 주파수 응답, 48 kHz 기준"));
}

void ResponsePlot::rebuildCurves(const QRectF& plot, int columns)
{
    plottedArea_ = plot;
    plottedColumns_ = columns;
    plottedSelection_ = selected_;
    plottedFilters_ = filters_;
    responseCurve_ = {};
    selectedCurve_ = {};
    constexpr double sampleRate = 48000;
    std::vector<BiQuad> sections;
    std::vector<bool> enabledSections;
    std::vector<FilterNode> points;
    int selectedSection = -1;
    std::vector<double> frequencies;
    const auto addFrequency = [&](double hz) {
        if (std::isfinite(hz) && hz >= 20 && hz <= 20000) frequencies.push_back(hz);
    };
    for (int row = 0; row < filters_.size(); ++row)
    {
        const auto filter = filters_.at(row).toObject();
        if (graphic_)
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
        if (frequency <= 0 || frequency >= sampleRate / 2 || width <= 0) continue;
        addFrequency(frequency);
        // Sample around each resonance as well as across the visible pixel grid.
        const double span = isBandwidthOrSlope && !shelf ? width * std::log(2.0) :
            1.0 / (isBandwidthOrSlope ? 1.0 : width);
        for (const double offset : {-2., -1., -.5, -.25, -.125, .125, .25, .5, 1., 2.})
            addFrequency(frequency * std::exp(span * offset));
        if (row == selected_) selectedSection = static_cast<int>(sections.size());
        enabledSections.push_back(filter.value("enabled").toBool(true));
        sections.emplace_back(static_cast<BiQuad::Type>(type),
            gain, frequency, sampleRate, width, isBandwidthOrSlope);
    }

    for (int i = 0; i <= columns; ++i)
        frequencies.push_back(20 * std::pow(1000.0, static_cast<double>(i) / columns));
    std::sort(frequencies.begin(), frequencies.end());
    frequencies.erase(std::unique(frequencies.begin(), frequencies.end()), frequencies.end());
    GainIterator graphicCurve(points);
    const auto gainAt = [sampleRate](BiQuad& section, double hz) {
        auto db = section.gainAt(hz, sampleRate);
        if (!std::isfinite(db))
        {
            // At an exact transfer-function zero the dB response has no finite value.
            db = section.gainAt(hz * (1 + 1e-5), sampleRate);
            if (!std::isfinite(db)) db = -160;
        }
        return db;
    };
    for (const auto hz : frequencies)
    {
        double db = graphic_ ? graphicCurve.gainAt(hz) : 0;
        for (size_t j = 0; j < sections.size(); ++j)
            if (enabledSections[j]) db += gainAt(sections[j], hz);
        const auto point = location(hz, db);
        if (responseCurve_.elementCount() == 0) responseCurve_.moveTo(point);
        else responseCurve_.lineTo(point);
        if (selectedSection >= 0)
        {
            const auto selected = location(hz, gainAt(sections[selectedSection], hz));
            if (selectedCurve_.elementCount() == 0) selectedCurve_.moveTo(selected);
            else selectedCurve_.lineTo(selected);
        }
    }
    handles_.clear();
    for (const auto& entry : filters_)
    {
        const auto filter = entry.toObject();
        const auto hz = filter.value("hz").toDouble(1000);
        double db = filter.value("type").toInt(5) >= 5 ? filter.value("gain").toDouble() : 0;
        if (!graphic_ && filter.value("enabled").toBool(true))
        {
            db = 0;
            for (size_t j = 0; j < sections.size(); ++j)
                if (enabledSections[j]) db += gainAt(sections[j], hz);
        }
        handles_.append(location(hz, std::clamp(db, -range_, range_)));
    }

}

void ResponsePlot::paintEvent(QPaintEvent*)
{
    const auto plot = axes();
    if (plot.width() <= 0 || plot.height() <= 0) return;
    const int columns = qMax(200, qCeil(plot.width() * devicePixelRatioF()));
    if (plottedArea_ != plot || plottedColumns_ != columns ||
        plottedSelection_ != selected_ || plottedFilters_ != filters_)
        rebuildCurves(plot, columns);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(palette().color(QPalette::AlternateBase));
    painter.drawRoundedRect(plot, 6, 6);
    painter.setBrush(Qt::NoBrush);
    const auto grid = palette().color(QPalette::Mid);
    const auto axisLabel = palette().color(QPalette::Disabled, QPalette::Text);
    const auto x = [&](double hz) { return location(hz, 0).x(); };
    const auto y = [&](double db) { return location(20, db).y(); };
    for (int hz : {20, 100, 1000, 10000, 20000})
    {
        painter.setPen(grid);
        painter.drawLine(QPointF(x(hz), plot.top()), QPointF(x(hz), plot.bottom()));
        painter.setPen(axisLabel);
        painter.drawText(QPointF(x(hz) - 13, plot.bottom() + 18),
            hz >= 1000 ? QString::number(hz / 1000) + "k" : QString::number(hz));
    }
    for (int db = -24; db <= 24; db += 6)
    {
        painter.setPen(QPen(palette().color(db == 0 ? QPalette::Text : QPalette::Mid), 1,
            db % 12 ? Qt::DotLine : Qt::SolidLine));
        painter.drawLine(QPointF(plot.left(), y(db)), QPointF(plot.right(), y(db)));
        painter.setPen(axisLabel);
        if (db % 12 == 0) painter.drawText(QPointF(4, y(db) + 4), QString::number(db));
    }

    painter.save();
    painter.setClipRect(plot);
    painter.setPen(QPen(palette().color(QPalette::Accent), 2.25));
    painter.drawPath(responseCurve_);
    if (!selectedCurve_.isEmpty())
    {
        painter.setPen(QPen(palette().color(QPalette::Text), 1.2, Qt::DashLine));
        painter.drawPath(selectedCurve_);
    }
    painter.restore();
    for (int row = 0; row < filters_.size(); ++row)
    {
        const auto filter = filters_.at(row).toObject();
        const bool active = filter.value("enabled").toBool(true);
        const bool selected = row == selected_;
        const auto ink = palette().color(active ? QPalette::Accent : QPalette::Text);
        painter.setPen(QPen(ink, selected ? 2 : 1.5, active ? Qt::SolidLine : Qt::DashLine));
        painter.setBrush(selected ? ink : palette().color(QPalette::Base));
        const auto point = handles_.at(row);
        if (point.y() >= plot.top() && point.y() <= plot.bottom())
            painter.drawEllipse(point, selected ? 5 : 4, selected ? 5 : 4);
    }
}

QRectF ResponsePlot::axes() const
{
    return rect().adjusted(42, 14, -24, -23);
}

QPointF ResponsePlot::location(double hz, double db) const
{
    const auto plot = axes();
    return {plot.left() + plot.width() * std::log10(std::clamp(hz, 20.0, 20000.0) / 20) / 3,
        plot.center().y() - db * plot.height() / (2 * range_)};
}

QPointF ResponsePlot::values(QPointF at) const
{
    const auto plot = axes();
    if (plot.width() <= 0 || plot.height() <= 0) return {20, 0};
    const double x = std::clamp((at.x() - plot.left()) / plot.width(), 0.0, 1.0);
    const double db = std::clamp(2 * range_ * (plot.center().y() - at.y()) / plot.height(), -range_, range_);
    return {std::round(20 * std::pow(1000.0, x) * 100) / 100, std::round(db * 100) / 100};
}

int ResponsePlot::hit(QPointF at) const
{
    double closest = 12;
    int result = -1;
    for (int i = 0; i < qMin(handles_.size(), filters_.size()); ++i)
    {
        const auto point = handles_.at(i);
        if (point.y() < axes().top() || point.y() > axes().bottom()) continue;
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
    update();
    if (selected_ < 0 || !pointMoved) return;
    moving_ = selected_;
    dragStart_ = dragLast_ = event->position();
    const auto filter = filters_.at(moving_).toObject();
    original_ = {filter.value("hz").toDouble(1000), filter.value("gain").toDouble()};
}

void ResponsePlot::mouseMoveEvent(QMouseEvent* event)
{
    if (moving_ < 0)
    {
        const int row = hit(event->position());
        const auto point = row < 0 ? QJsonObject{} : filters_.at(row).toObject();
        const auto text = row < 0 ? QString{} :
            QStringLiteral("%1 Hz · %2 dB").arg(point.value("hz").toDouble(), 0, 'f', 2)
                .arg(point.value("gain").toDouble(), 0, 'f', 2);
        if (toolTip() != text) setToolTip(text);
        return;
    }
    dragLast_ = event->position();
    const bool variableGain = graphic_ || filters_.at(moving_).toObject().value("type").toInt(5) >= 5;
    auto point = location(original_.x(), variableGain ? original_.y() : 0);
    const qreal factor = event->modifiers() & Qt::ShiftModifier ? 0.2 : 1;
    point += (event->position() - dragStart_) * factor;
    auto draft = values(point);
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
    update();
}

void ResponsePlot::keyPressEvent(QKeyEvent* event)
{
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
