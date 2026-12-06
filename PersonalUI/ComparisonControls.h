#pragma once

#include "OutputAnalysis.h"
#include <QDial>
#include <QLineEdit>
#include <QSlider>
#include <QWidget>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QLocale>
#include <algorithm>
#include <functional>
#include <cmath>

namespace ui
{
inline QString parameterText(double value)
{
    return QLocale::c().toString(value, 'g', QLocale::FloatingPointShortest);
}

class ParameterDial final : public QDial
{
public:
    ParameterDial()
    {
        setProperty("comparisonWheel", true);
        setRange(0, 1000);
        setFixedSize(32, 32);
    }
    std::function<void(int, bool)> delta;
    std::function<void()> reset, finished, selected;
protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) return QDial::mousePressEvent(event);
        last_ = event->globalPosition();
        dragging_ = true;
        remainder_ = 0;
        setFocus(Qt::MouseFocusReason);
        if (selected) selected();
        event->accept();
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!dragging_ || !(event->buttons() & Qt::LeftButton)) return;
        const auto movement = event->globalPosition() - last_;
        last_ = event->globalPosition();
        remainder_ += (movement.x() - movement.y()) * (event->modifiers() & Qt::ShiftModifier ? .25 : 2.5);
        const auto steps = static_cast<int>(remainder_);
        remainder_ -= steps;
        if (steps && delta) delta(steps, true);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && dragging_)
        {
            dragging_ = false;
            if (finished) finished();
        }
    }
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && reset) reset();
    }
    void wheelEvent(QWheelEvent* event) override
    {
        const int movement = event->angleDelta().y() / 120;
        if (movement && delta) delta(movement * (event->modifiers() & Qt::ShiftModifier ? 1 : 8), false);
        event->accept();
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if (delta && (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down ||
                event->key() == Qt::Key_Left || event->key() == Qt::Key_Right))
        {
            const int direction = event->key() == Qt::Key_Up || event->key() == Qt::Key_Right ? 1 : -1;
            delta(direction * (event->modifiers() & Qt::ShiftModifier ? 1 : 8), false);
            event->accept();
            return;
        }
        QDial::keyPressEvent(event);
    }
private:
    QPointF last_;
    double remainder_{};
    bool dragging_{};
};

class ComparisonParameter final : public QWidget
{
public:
    ComparisonParameter()
    {
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(1, 0, 1, 0);
        layout->setSpacing(3);
        layout->addWidget(&dial_);
        layout->addWidget(&value_, 1);
        value_.setMinimumWidth(33);
        value_.setMaximumWidth(72);
        value_.setStyleSheet(QStringLiteral("QLineEdit { padding: 2px 4px; }"));
        dial_.delta = [this](int steps, bool gesture) {
            const auto increment = static_cast<double>(steps) / 1000.;
            const auto candidate = logarithmic_ ? exact_ * std::pow(maximum_ / minimum_, increment) :
                exact_ + (maximum_ - minimum_) * increment;
            if (changed) changed(std::clamp(candidate, std::min(exact_, minimum_), std::max(exact_, maximum_)), gesture);
        };
        dial_.reset = [this] { if (changed) changed(default_, false); };
        connect(&value_, &QLineEdit::editingFinished, this, [this] {
            if (!value_.isModified()) return;
            bool ok{};
            const auto next = value_.text().trimmed().toDouble(&ok);
            value_.setModified(false);
            if (ok && std::isfinite(next) && changed) changed(next, false);
            else value_.setText(parameterText(exact_));
        });
    }
    void configure(const QString& label, double value, double minimum, double maximum, bool logarithmic, double reset)
    {
        exact_ = value;
        minimum_ = minimum;
        maximum_ = maximum;
        logarithmic_ = logarithmic;
        default_ = reset;
        dial_.setAccessibleName(label);
        value_.setAccessibleName(label);
        dial_.setToolTip(label);
        const double bounded = std::clamp(value, minimum, maximum);
        const double position = logarithmic ? std::log(bounded / minimum) / std::log(maximum / minimum) :
            (bounded - minimum) / (maximum - minimum);
        dial_.setValue(qRound(1000 * position));
        if (!value_.hasFocus() || !value_.isModified()) value_.setText(parameterText(value));
    }
    std::function<void(double, bool)> changed;
    ParameterDial dial_;
private:
    QLineEdit value_;
    double exact_{}, minimum_{}, maximum_{}, default_{};
    bool logarithmic_{};
};

class OutputMeterWidget final : public QWidget
{
public:
    OutputMeterWidget()
    {
        setMinimumWidth(26);
        setAccessibleName(QStringLiteral("출력 레벨 dBFS"));
    }
    void showMeasurement(OutputMeasurement reading)
    {
        reading.spectrum.clear();
        reading_ = std::move(reading);
        update();
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter paint(this);
        const int count = reading_.active ? reading_.meterChannels : 1;
        const int w = std::max(1, (width() - 5) / std::max(1, count));
        for (int i = 0; i < count; ++i)
        {
            const QRect track(2 + i * (w + 1), 0, w - 1, std::max(1, height() - 22));
            paint.fillRect(track, palette().brush(QPalette::Mid));
            const double db = reading_.active ? 20 * std::log10(std::max(1e-5f, reading_.peaks[i])) : -100;
            const int fill = qRound(std::clamp((db + 60) / 60, 0., 1.) * track.height());
            paint.fillRect(QRect(track.left(), track.bottom() - fill, track.width(), fill),
                db >= -1 ? QColor("#ce522b") : palette().color(QPalette::Accent));
            paint.setPen(palette().color(QPalette::Text));
            if (reading_.active && reading_.peakHold[i] > .001f)
            {
                const auto dbHold = 20 * std::log10(reading_.peakHold[i]);
                const auto y = track.bottom() - qRound(std::clamp((dbHold + 60.) / 60., 0., 1.) * track.height());
                paint.drawLine(track.left(), y, track.right(), y);
            }
            if (count == 2)
                paint.drawText(QRect(track.left(), track.bottom() + 3, w, 17), Qt::AlignCenter, i ? "R" : "L");
        }
        if (!reading_.active) paint.drawText(rect().adjusted(0, 0, 0, -2), Qt::AlignBottom | Qt::AlignHCenter, QStringLiteral("—"));
    }
private:
    OutputMeasurement reading_;
};
}
