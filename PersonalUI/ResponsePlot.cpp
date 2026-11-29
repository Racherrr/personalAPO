#include "ResponsePlot.h"
#include <cfloat>
#include "../filters/BiQuad.h"

#include <QJsonObject>
#include <QPainter>
#include <QMouseEvent>
#include <QPainterPath>
#include <algorithm>
#include <cmath>
#include <vector>
#include <utility>

ResponsePlot::ResponsePlot(QJsonArray filters, QWidget* parent)
    : QWidget(parent), filters_(std::move(filters))
{
    setMinimumHeight(145);
    setAccessibleName(QStringLiteral("노드 주파수 응답, 48 kHz 기준"));
}

void ResponsePlot::paintEvent(QPaintEvent*)
{
    constexpr double sampleRate = 48000;
    std::vector<BiQuad> sections;
    for (const auto& value : filters_)
    {
        const auto filter = value.toObject();
        if (!filter.value("enabled").toBool(true)) continue;
        const auto type = filter.value("type").toInt(BiQuad::PEAKING);
        if (type < BiQuad::LOW_PASS || type > BiQuad::HIGH_SHELF) continue;
        sections.emplace_back(static_cast<BiQuad::Type>(type),
            std::clamp(filter.value("gain").toDouble(), -24.0, 24.0),
            std::clamp(filter.value("hz").toDouble(1000), 20.0, 20000.0), sampleRate,
            std::clamp(filter.value("q").toDouble(1), 0.1, 30.0), false);
    }

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF plot = rect().adjusted(42, 14, -24, -23);
    if (plot.width() <= 0 || plot.height() <= 0) return;
    const auto x = [&](double hz) { return plot.left() + plot.width() * std::log10(hz / 20) / 3; };
    const auto y = [&](double db) { return plot.center().y() - db * plot.height() / 48; };
    const auto grid = palette().color(QPalette::Mid);
    for (int hz : {20, 100, 1000, 10000, 20000})
    {
        painter.setPen(grid);
        painter.drawLine(QPointF(x(hz), plot.top()), QPointF(x(hz), plot.bottom()));
        painter.setPen(palette().text().color());
        painter.drawText(QPointF(x(hz) - 13, plot.bottom() + 18),
            hz >= 1000 ? QString::number(hz / 1000) + "k" : QString::number(hz));
    }
    for (int db : {-24, -12, 0, 12, 24})
    {
        painter.setPen(grid);
        painter.drawLine(QPointF(plot.left(), y(db)), QPointF(plot.right(), y(db)));
        painter.setPen(palette().text().color());
        painter.drawText(QPointF(4, y(db) + 4), QString::number(db));
    }

    QPainterPath curve;
    for (int i = 0; i <= 200; ++i)
    {
        const double hz = 20 * std::pow(1000.0, i / 200.0);
        double db = 0;
        for (auto& section : sections)
            db += section.gainAt(hz, sampleRate);
        const QPointF point(x(hz), y(std::isfinite(db) ? std::clamp(db, -24.0, 24.0) : 0));
        if (i == 0) curve.moveTo(point);
        else curve.lineTo(point);
    }
    painter.setPen(QPen(palette().color(QPalette::Accent), 2));
    painter.drawPath(curve);
    painter.setBrush(palette().base());
    for (const auto& value : filters_)
    {
        const auto filter = value.toObject();
        const int type = filter.value("type").toInt(5);
        if (!filter.value("enabled").toBool(true) || type < 5 || type > 7) continue;
        painter.drawEllipse(QPointF(x(std::clamp(filter.value("hz").toDouble(1000), 20.0, 20000.0)),
            y(std::clamp(filter.value("gain").toDouble(), -24.0, 24.0))), 4, 4);
    }
}

void ResponsePlot::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !pointMoved) return;
    const QRectF plot = rect().adjusted(42, 14, -24, -23);
    double closest = 12;
    for (int i = 0; i < filters_.size(); ++i)
    {
        const auto filter = filters_.at(i).toObject();
        const int type = filter.value("type").toInt(5);
        if (!filter.value("enabled").toBool(true) || type < 5 || type > 7) continue;
        const double hz = std::clamp(filter.value("hz").toDouble(1000), 20.0, 20000.0);
        const double db = std::clamp(filter.value("gain").toDouble(), -24.0, 24.0);
        const QPointF point(plot.left() + plot.width() * std::log10(hz / 20) / 3,
            plot.center().y() - db * plot.height() / 48);
        const auto distance = QLineF(point, event->position()).length();
        if (distance < closest)
        {
            closest = distance;
            moving_ = i;
        }
    }
}

void ResponsePlot::mouseReleaseEvent(QMouseEvent* event)
{
    const QRectF plot = rect().adjusted(42, 14, -24, -23);
    if (moving_ < 0 || event->button() != Qt::LeftButton || !pointMoved ||
        plot.width() <= 0 || plot.height() <= 0) return;
    const int index = std::exchange(moving_, -1);
    const double x = std::clamp((event->position().x() - plot.left()) / plot.width(), 0.0, 1.0);
    const double gain = std::clamp(48 * (plot.center().y() - event->position().y()) / plot.height(), -24.0, 24.0);
    pointMoved(index, std::round(20 * std::pow(1000.0, x)), std::round(gain * 100) / 100);
}
