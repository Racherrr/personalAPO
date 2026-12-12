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

// Display formatting is deliberately separate from the lossless APO serialization.
inline QString parameterDisplayText(double value, int decimals)
{
    const auto text = QLocale::c().toString(value, 'f', decimals);
    // Avoid a negative zero label while retaining the underlying exact value.
    return text.startsWith(u'-') && text.toDouble() == 0. ? text.mid(1) : text;
}

class ParameterDial final : public QDial
{
public:
    ParameterDial()
    {
        setProperty("comparisonWheel", true);
        setRange(0, 1000);
        setFixedSize(34, 34);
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
        layout->setContentsMargins(2, 0, 2, 0);
        layout->setSpacing(5);
        layout->addWidget(&dial_);
        layout->addWidget(&value_, 1);
        value_.installEventFilter(this);
        value_.setMinimumWidth(44);
        value_.setMaximumWidth(100);
        value_.setAlignment(Qt::AlignCenter);
        value_.setStyleSheet(QStringLiteral("QLineEdit { padding: 3px 6px; border-radius: 6px; min-height: 20px; }"));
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
            else value_.setText(parameterDisplayText(exact_, decimals_));
        });
    }
    void configure(const QString& label, double value, double minimum, double maximum, bool logarithmic, double reset, int decimals)
    {
        decimals_ = decimals;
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
        value_.setToolTip(parameterText(value));
        if (!value_.hasFocus() || !value_.isModified()) value_.setText(parameterDisplayText(value, decimals_));
    }
    std::function<void(double, bool)> changed;
    ParameterDial dial_;
    std::function<void()> selected;
private:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == &value_ && (event->type() == QEvent::FocusIn ||
            event->type() == QEvent::MouseButtonPress) && selected) selected();
        return QWidget::eventFilter(watched, event);
    }
    QLineEdit value_;
    double exact_{}, minimum_{}, maximum_{}, default_{};
    bool logarithmic_{};
    int decimals_{3};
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
        paint.setRenderHint(QPainter::Antialiasing);
        const int count = reading_.active ? reading_.meterChannels : 1;
        const int w = std::max(4, (width() - 6) / std::max(1, count));
        for (int i = 0; i < count; ++i)
        {
            const QRect track(2 + i * (w + 2), 0, w - 1, std::max(1, height() - 22));
            paint.setPen(Qt::NoPen);
            paint.setBrush(palette().color(QPalette::Mid));
            paint.drawRoundedRect(track, 3, 3);
            const double db = reading_.active ? 20 * std::log10(std::max(1e-5f, reading_.peaks[i])) : -100;
            const int fill = qRound(std::clamp((db + 60) / 60, 0., 1.) * track.height());
            if (fill > 0)
            {
                paint.setBrush(db >= -1 ? QColor("#e05252") : palette().color(QPalette::Accent));
                paint.drawRoundedRect(QRect(track.left(), track.bottom() - fill, track.width(), fill), 2, 2);
            }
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
        if (!reading_.active)
        {
            paint.setPen(palette().color(QPalette::Disabled, QPalette::Text));
            paint.drawText(rect().adjusted(0, 0, 0, -2), Qt::AlignBottom | Qt::AlignHCenter, QStringLiteral("—"));
        }
    }
private:
    OutputMeasurement reading_;
};
}
