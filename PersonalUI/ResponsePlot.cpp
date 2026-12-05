#include "ResponsePlot.h"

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
    const bool dataChanged = plottedColumns_ != columns || plottedFilters_ != filters_;
    if (dataChanged)
    {
        calculator_.rebuild(filters_, columns, graphic_);
        plottedColumns_ = columns;
        plottedFilters_ = filters_;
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
        responseCurve_ = project(calculator_.combined());
        handles_.clear();
        for (const auto& handle : calculator_.handles())
            handles_.append(location(handle.x(), std::clamp(handle.y(), -range_, range_)));
        plottedArea_ = plot;
    }
    if (dataChanged || selected_ != plottedSelection_)
    {
        selectedResponse_ = calculator_.selected(selected_);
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
