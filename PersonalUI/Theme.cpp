#include "Theme.h"

#include <QApplication>
#include <QAbstractSpinBox>
#include <QAbstractSlider>
#include <QComboBox>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QWheelEvent>
#include <QScrollBar>
#include <QFontDatabase>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QWidget>
#include <QFocusEvent>
#include <QStyleOptionButton>
#include <QStyleOptionComboBox>
#include <QProxyStyle>
#include <QDial>
#include <QMouseEvent>
#include <QPointer>
#include <QMessageBox>
#include <QDialog>
#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#endif

namespace
{
class ControlStyle final : public QProxyStyle
{
public:
    ControlStyle() : QProxyStyle(QStringLiteral("Fusion")) {}

    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
        const QWidget* widget) const override
    {
        const auto* combo = qstyleoption_cast<const QStyleOptionComboBox*>(option);
        if (element == CE_ComboBoxLabel && combo && widget && widget->property("parameterLabel").toBool())
        {
            const auto labelRect = combo->rect.adjusted(14, 0, -14, 0);
            drawItemText(painter, labelRect, Qt::AlignCenter | Qt::TextSingleLine,
                combo->palette, true, combo->fontMetrics.elidedText(combo->currentText, Qt::ElideRight, labelRect.width()),
                QPalette::Text);
            return;
        }
        QProxyStyle::drawControl(element, option, painter, widget);
    }

    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option,
        QPainter* painter, const QWidget* widget) const override
    {
        const auto* dial = qstyleoption_cast<const QStyleOptionSlider*>(option);
        if (control != CC_Dial || !dial)
        {
            QProxyStyle::drawComplexControl(control, option, painter, widget);
            return;
        }

        const QPointF center = QRectF(dial->rect).center();
        const qreal radius = qMax(1.0, qMin(dial->rect.width(), dial->rect.height()) * 0.5 - 4.0);
        const qreal fraction = sliderPositionFromValue(dial->minimum, dial->maximum,
            dial->sliderPosition, 1000, false) / 1000.0;
        const auto& palette = dial->palette;
        const bool enabled = dial->state.testFlag(State_Enabled);
        const bool hovered = dial->state.testFlag(State_MouseOver) ||
            (widget && widget->property("keyboardFocus").toBool());
        const auto accent = palette.color(enabled ? QPalette::Accent : QPalette::Mid);
        const QRectF track(center.x() - radius, center.y() - radius, 2 * radius, 2 * radius);
        const auto angle = (225.0 - 270.0 * fraction) * 0.017453292519943295;
        const QPointF tick(std::cos(angle), -std::sin(angle));
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        // Outer arc track
        auto trackColor = palette.color(QPalette::Mid);
        trackColor.setAlpha(enabled ? 140 : 70);
        painter->setPen(QPen(trackColor, 2.5, Qt::SolidLine, Qt::RoundCap));
        painter->drawArc(track, 225 * 16, -270 * 16);
        // Active value arc
        if (fraction > 0.002)
        {
            painter->setPen(QPen(accent, 2.75, Qt::SolidLine, Qt::RoundCap));
            painter->drawArc(track, 225 * 16, qRound(-270 * 16 * fraction));
        }
        // Inner knob cap
        const qreal capRadius = qMax(0.0, radius - 4.2);
        painter->setPen(QPen(hovered ? accent : palette.color(QPalette::Mid), 1.0));
        painter->setBrush(hovered ? palette.color(QPalette::Highlight) : palette.color(QPalette::Button));
        painter->drawEllipse(center, capRadius, capRadius);
        // Indicator line
        painter->setPen(QPen(enabled ? (hovered ? accent : palette.color(QPalette::Text)) : palette.color(QPalette::Disabled, QPalette::Text),
            1.9, Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(center + tick * (capRadius * 0.35), center + tick * (capRadius - 1.5));
        painter->restore();
    }
};

// Apply the app palette even when Windows uses the opposite theme.
bool updateCaption(QWidget& window, const QPalette& colors)
{
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() != "windows") return true;
    HIGHCONTRASTW contrast{sizeof(HIGHCONTRASTW)};
    const bool highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON);
    const auto hwnd = reinterpret_cast<HWND>(window.winId());
    const DWM_WINDOW_CORNER_PREFERENCE corner = highContrast ? DWMWCP_DEFAULT : DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    const BOOL immersive = !highContrast && colors.color(QPalette::Window).lightness() < 128;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersive, sizeof(immersive));
    // Windows 11 supports explicit frame colors. Older systems keep their native fallback.
    const auto color = [&](QPalette::ColorRole role) -> COLORREF {
        const auto c = colors.color(role);
        return highContrast ? DWMWA_COLOR_DEFAULT : RGB(c.red(), c.green(), c.blue());
    };
    const COLORREF caption = color(QPalette::AlternateBase), text = color(QPalette::WindowText);
    DwmSetWindowAttribute(hwnd, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    DwmSetWindowAttribute(hwnd, DWMWA_TEXT_COLOR, &text, sizeof(text));
    return !highContrast;
#else
    Q_UNUSED(window);
    Q_UNUSED(colors);
    return true;
#endif
}

class KeyboardFocus final : public QObject
{
public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        // Studio dials own drag, wheel and gesture history. Do not consume their mouse events.
        if (auto* dial = qobject_cast<QDial*>(watched); dial && !dial->property("comparisonWheel").toBool())
        {
            const auto type = event->type();
            if (type == QEvent::UngrabMouse && dial == dragged_)
            {
                dragged_.clear();
                dial->setSliderDown(false);
            }
            if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick)
            {
                const auto* mouse = static_cast<QMouseEvent*>(event);
                if (mouse->button() == Qt::LeftButton)
                {
                    dragged_ = dial;
                    startX_ = mouse->globalPosition().x();
                    startValue_ = dial->value();
                    dial->setFocus(Qt::MouseFocusReason);
                    dial->setSliderDown(true);
                    return true;
                }
            }
            if (dial == dragged_ && (type == QEvent::MouseMove || type == QEvent::MouseButtonRelease))
            {
                const auto* mouse = static_cast<QMouseEvent*>(event);
                if (type == QEvent::MouseButtonRelease && mouse->button() != Qt::LeftButton) return false;
                const double range = static_cast<double>(dial->maximum()) - dial->minimum();
                const double value = startValue_ + (mouse->globalPosition().x() - startX_) * range / 280.0;
                dial->setSliderPosition(qRound(qBound<double>(dial->minimum(), value, dial->maximum())));
                if (type == QEvent::MouseButtonRelease)
                {
                    dragged_.clear();
                    dial->setSliderDown(false);
                }
                return true;
            }
        }
        if (event->type() == QEvent::Show)
        {
            auto* dialog = qobject_cast<QDialog*>(watched);
            if (dialog && dialog->isWindow() && !updateCaption(*dialog, QApplication::palette())) return false;
            if (auto* box = qobject_cast<QMessageBox*>(watched))
            {
                const auto colors = box->palette();
                const auto kind = box->icon();
                if (kind != QMessageBox::NoIcon && !box->property("personalApoMessageIcon").toBool())
                {
                    box->setProperty("personalApoMessageIcon", true);
                    const auto dpr = box->devicePixelRatioF();
                    QPixmap icon(qRound(36 * dpr), qRound(36 * dpr));
                    icon.setDevicePixelRatio(dpr);
                    icon.fill(Qt::transparent);
                    QPainter painter(&icon);
                    painter.setRenderHint(QPainter::Antialiasing);
                    const auto accent = kind == QMessageBox::Critical ? QColor("#e05252") :
                        kind == QMessageBox::Warning ? QColor("#d99a36") : colors.color(QPalette::Accent);
                    auto surface = accent;
                    surface.setAlpha(35);
                    painter.setBrush(surface);
                    painter.setPen(QPen(accent, 1.5));
                    painter.drawRoundedRect(QRectF(2, 2, 32, 32), 10, 10);
                    auto font = painter.font();
                    font.setPixelSize(21);
                    font.setBold(true);
                    painter.setFont(font);
                    painter.drawText(QRectF(2, 2, 32, 32), Qt::AlignCenter,
                        kind == QMessageBox::Question ? QStringLiteral("?") :
                        kind == QMessageBox::Information ? QStringLiteral("i") : QStringLiteral("!"));
                    painter.end();
                    box->setIconPixmap(icon);
                }
            }
        }
        if (event->type() == QEvent::Wheel)
        {
            for (auto* widget = qobject_cast<QWidget*>(watched); widget; widget = widget->parentWidget())
            {
                if (widget->property("comparisonWheel").toBool()) return false;
                if (qobject_cast<QAbstractItemView*>(widget)) break;
                if (qobject_cast<QAbstractSpinBox*>(widget) || qobject_cast<QComboBox*>(widget) ||
                    (qobject_cast<QAbstractSlider*>(widget) && !qobject_cast<QScrollBar*>(widget)) ||
                    widget->property("personalApoPlot").toBool())
                {
                    auto* wheel = static_cast<QWheelEvent*>(event);
                    for (auto* parent = widget->parentWidget(); parent; parent = parent->parentWidget())
                    {
                        auto* scroll = qobject_cast<QAbstractScrollArea*>(parent);
                        if (!scroll) continue;
                        auto* viewport = scroll->viewport();
                        const auto local = viewport->mapFromGlobal(wheel->globalPosition());
                        QWheelEvent forwarded(local, wheel->globalPosition(), wheel->pixelDelta(), wheel->angleDelta(),
                            wheel->buttons(), wheel->modifiers(), wheel->phase(), wheel->inverted(), wheel->source(),
                            wheel->pointingDevice());
                        forwarded.ignore();
                        QApplication::sendEvent(viewport, &forwarded);
                        if (forwarded.isAccepted()) break;
                    }
                    event->accept();
                    return true;
                }
            }
        }
        const bool mouse = event->type() == QEvent::MouseButtonPress;
        if (!mouse && event->type() != QEvent::FocusIn && event->type() != QEvent::FocusOut) return false;
        auto* widget = mouse ? QApplication::focusWidget() : qobject_cast<QWidget*>(watched);
        if (!widget) return false;
        const bool keyboard = event->type() == QEvent::FocusIn &&
            (static_cast<QFocusEvent*>(event)->reason() == Qt::TabFocusReason || static_cast<QFocusEvent*>(event)->reason() == Qt::BacktabFocusReason);
        if (widget->property("keyboardFocus").toBool() != keyboard)
        {
            widget->setProperty("keyboardFocus", keyboard);
            widget->style()->unpolish(widget);
            widget->style()->polish(widget);
            widget->update();
        }
        return false;
    }
private:
    QPointer<QDial> dragged_;
    qreal startX_{};
    int startValue_{};

};

class LineIcon final : public QIconEngine
{
public:
    explicit LineIcon(ui::Glyph symbol) : symbol_(symbol) {}
    QIconEngine* clone() const override { return new LineIcon(symbol_); }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        QPixmap image(size);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        paint(&painter, image.rect(), mode, state);
        return image;
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override
    {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(QRectF(rect).center());
        const qreal scale = qMin(rect.width(), rect.height()) / 24.0;
        painter->scale(scale, scale);
        painter->translate(-12, -12);
        const QColor color = QApplication::palette().color(
            mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active,
            mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::Text);
        const auto ink = symbol_ == ui::Glyph::studio && mode != QIcon::Disabled ?
            QApplication::palette().color(QPalette::Window) : color;
        painter->setPen(QPen(ink, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        QPainterPath path;
        using ui::Glyph;
        switch (symbol_)
        {
        case Glyph::speaker:
            path.moveTo(3, 9); path.lineTo(7, 9); path.lineTo(12, 5); path.lineTo(12, 19);
            path.lineTo(7, 15); path.lineTo(3, 15); path.closeSubpath();
            path.moveTo(16, 8); path.quadTo(20, 12, 16, 16);
            path.moveTo(19, 5); path.quadTo(25, 12, 19, 19);
            break;
        case Glyph::mic:
            painter->drawRoundedRect(QRectF(9, 3, 6, 11), 3, 3);
            path.moveTo(6, 11); path.cubicTo(6, 20, 18, 20, 18, 11);
            path.moveTo(12, 18); path.lineTo(12, 21);
            path.moveTo(9, 21); path.lineTo(15, 21);
            break;
        case Glyph::grip:
            for (int y : {6, 12, 18})
                for (int x : {9, 15}) painter->drawPoint(QPoint(x, y));
            break;
        case Glyph::expand:
            path.moveTo(9, 6); path.lineTo(15, 12); path.lineTo(9, 18);
            break;
        case Glyph::collapse:
            path.moveTo(6, 9); path.lineTo(12, 15); path.lineTo(18, 9);
            break;
        case Glyph::add:
            painter->drawLine(5, 12, 19, 12);
            painter->drawLine(12, 5, 12, 19);
            break;
        case Glyph::edit:
            path.moveTo(5, 15); path.lineTo(16, 4); path.lineTo(20, 8);
            path.lineTo(9, 19); path.lineTo(4, 20); path.closeSubpath();
            break;
        case Glyph::copy:
            painter->drawRoundedRect(QRectF(8, 8, 12, 12), 2, 2);
            path.moveTo(4, 15); path.lineTo(4, 4); path.lineTo(15, 4);
            break;
        case Glyph::remove:
            path.moveTo(4, 7); path.lineTo(20, 7);
            path.moveTo(9, 7); path.lineTo(9, 4); path.lineTo(15, 4); path.lineTo(15, 7);
            path.moveTo(6, 7); path.lineTo(7, 20); path.lineTo(17, 20); path.lineTo(18, 7);
            break;
        case Glyph::folder:
            path.moveTo(3, 19); path.lineTo(3, 5); path.lineTo(10, 5); path.lineTo(13, 8);
            path.lineTo(21, 8); path.lineTo(21, 19); path.closeSubpath();
            break;
        case Glyph::refresh:
            painter->drawArc(QRectF(4, 4, 16, 16), 35 * 16, 295 * 16);
            path.moveTo(14, 8); path.lineTo(20, 8); path.lineTo(20, 3);
            break;
        case Glyph::exportFile:
        case Glyph::up:
        case Glyph::down:
            if (symbol_ == Glyph::down) { painter->translate(0, 24); painter->scale(1, -1); }
            path.moveTo(7, 10); path.lineTo(12, 5); path.lineTo(17, 10);
            path.moveTo(12, 5); path.lineTo(12, 17);
            if (symbol_ == Glyph::exportFile) { path.moveTo(5, 20); path.lineTo(19, 20); }
            break;
        case Glyph::save:
            painter->drawRoundedRect(QRectF(4, 4, 16, 16), 2, 2);
            path.moveTo(8, 4); path.lineTo(8, 9); path.lineTo(16, 9); path.lineTo(16, 4);
            path.moveTo(8, 20); path.lineTo(8, 14); path.lineTo(16, 14); path.lineTo(16, 20);
            break;
        case Glyph::power:
            painter->setPen(QPen(state == QIcon::On ? QColor(Qt::white) : QApplication::palette().color(QPalette::Disabled, QPalette::Text),
                2.4, Qt::SolidLine, Qt::RoundCap));
            painter->drawArc(QRectF(4, 5, 16, 16), 128 * 16, 284 * 16);
            painter->drawLine(12, 3, 12, 11);
            break;
        case Glyph::minimize:
            painter->drawLine(5, 16, 19, 16);
            break;
        case Glyph::maximize:
            painter->drawRoundedRect(QRectF(5, 5, 14, 14), 1, 1);
            break;
        case Glyph::restore:
            painter->drawRect(QRectF(5, 8, 11, 11));
            path.moveTo(8, 5); path.lineTo(19, 5); path.lineTo(19, 16);
            break;
        case Glyph::close:
            painter->drawLine(6, 6, 18, 18);
            painter->drawLine(18, 6, 6, 18);
            break;
        case Glyph::settings:
            for (int y : {5, 12, 19})
            {
                const int x = y == 12 ? 15 : 9;
                painter->drawEllipse(QPointF(x, y), 2, 2);
                painter->drawLine(3, y, x - 2, y);
                painter->drawLine(x + 2, y, 21, y);
            }
            break;
        case Glyph::devices:
            painter->drawRoundedRect(QRectF(3, 3, 18, 14), 2, 2);
            painter->drawLine(8, 21, 16, 21);
            painter->drawLine(12, 17, 12, 20);
            break;
        case Glyph::more:
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            for (int x : {6, 12, 18}) painter->drawEllipse(QPointF(x, 12), 1.7, 1.7);
            break;
        case Glyph::undo:
            path.moveTo(9, 7); path.lineTo(5, 11); path.lineTo(9, 15);
            path.moveTo(5, 11); path.lineTo(15, 11);
            path.cubicTo(19, 11, 20, 18, 14, 18);
            path.lineTo(10, 18);
            break;
        case Glyph::redo:
            path.moveTo(15, 7); path.lineTo(19, 11); path.lineTo(15, 15);
            path.moveTo(19, 11); path.lineTo(9, 11);
            path.cubicTo(5, 11, 4, 18, 10, 18);
            path.lineTo(14, 18);
            break;
        case Glyph::duplicate:
            painter->drawRoundedRect(QRectF(8, 8, 11, 11), 2, 2);
            path.moveTo(5, 15); path.lineTo(5, 5); path.lineTo(15, 5);
            break;
        case Glyph::studio:
            for (int x : {6, 12, 18})
            {
                const int y = x == 12 ? 9 : (x == 6 ? 15 : 13);
                painter->drawLine(x, 4, x, y - 2);
                painter->drawEllipse(QPointF(x, y), 2, 2);
                painter->drawLine(x, y + 2, x, 20);
            }
            break;
        case Glyph::keyboard:
            painter->setPen(QPen(ink, 1.55, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->drawRoundedRect(QRectF(1.8, 5.4, 20.4, 13.2), 2.5, 2.5);
            painter->setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap));
            for (int x : {6, 10, 14, 18})
                for (qreal y : {9., 12.}) painter->drawPoint(QPointF(x, y));
            painter->drawLine(QPointF(8, 15.1), QPointF(16, 15.1));
            break;
        case Glyph::cycle:
            path.moveTo(3, 11); path.lineTo(3, 9); path.quadTo(3, 6, 6, 6); path.lineTo(20, 6);
            path.moveTo(17, 3); path.lineTo(20, 6); path.lineTo(17, 9);
            path.moveTo(21, 13); path.lineTo(21, 15); path.quadTo(21, 18, 18, 18); path.lineTo(4, 18);
            path.moveTo(7, 15); path.lineTo(4, 18); path.lineTo(7, 21);
            break;
        case Glyph::analysis:
            path.moveTo(3, 16); path.cubicTo(7, 16, 8, 7, 12, 7);
            path.cubicTo(16, 7, 17, 14, 21, 12);
            painter->drawLine(3, 19, 21, 19);
            break;
        }
        painter->drawPath(path);
        painter->restore();
    }
private:
    ui::Glyph symbol_;
};

struct Colors
{
    const char* main;
    const char* sidebar;
    const char* surface;
    const char* border;
    const char* text;
    const char* muted;
    const char* selection;
    const char* accent;
    const char* accentHover;
    const char* disabled;
    const char* danger;
    const char* power;
    const char* menuHover;
};

constexpr Colors Light{"#F6F5EF", "#EFEEE7", "#FFFEFB", "#D9DCD4", "#192924", "#50635C",
    "#D7EDE4", "#096451", "#074C40", "#7B8580", "#AF303A", "#0E7059", "#E2E6DF"};
constexpr Colors Dark{"#171B20", "#13171B", "#22282E", "#363F47", "#F0F4F5", "#ABB7C1",
    "#1D443F", "#78E1C2", "#9BEED5", "#78838D", "#FF9496", "#13765E", "#303942"};
}

QIcon ui::glyph(Glyph symbol)
{
    return QIcon(new LineIcon(symbol));
}

QSize ui::glyphSize(Glyph symbol, const QFont& font)
{
    // Match visible strokes to Hangul ink, ignoring the icon canvas padding.
    const auto image = glyph(symbol).pixmap(QSize(64, 64), 1.).toImage();
    QRect bounds;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(image.pixel(x, y)) >= 96) bounds |= QRect(x, y, 1, 1);
    const int ink = QFontMetrics(font).tightBoundingRect(QStringLiteral("설정")).height();
    const int side = qBound(12, qRound(64. * ink / qMax(1, bounds.height())), 24);
    return QSize(side, side);
}

void ui::KeyboardCheckBox::focusInEvent(QFocusEvent* event)
{
    keyboardFocus_ = event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
    QCheckBox::focusInEvent(event);
}

void ui::KeyboardCheckBox::paintEvent(QPaintEvent*)
{
    QStyleOptionButton option;
    initStyleOption(&option);
    option.state &= ~QStyle::State_HasFocus;
    QPainter painter(this);
    style()->drawControl(QStyle::CE_CheckBox, &option, &painter, this);
    if (!hasFocus() || !keyboardFocus_ || !property("keyboardFocus").toBool()) return;
    const auto indicator = style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(palette().color(QPalette::Accent), 1.5));
    painter.drawRoundedRect(QRectF(indicator).adjusted(1, 1, -1, -1), 5, 5);
}

ui::ToggleSwitch::ToggleSwitch(const QString& text, QWidget* parent)
    : QCheckBox(text, parent)
{
    setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    setFocusPolicy(Qt::StrongFocus);
    animation_.setDuration(150);
    animation_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&animation_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        position_ = value.toReal();
        update();
    });
    connect(this, &QCheckBox::toggled, this, [this](bool on) {
        animation_.stop();
        const qreal end = on ? 1.0 : 0.0;
        if (isVisible() && position_ != end)
        {
            animation_.setStartValue(position_);
            animation_.setEndValue(end);
            animation_.start();
        }
        else
        {
            position_ = end;
            update();
        }
    });
}

QSize ui::ToggleSwitch::sizeHint() const
{
    return {text().isEmpty() ? 38 : 46 + fontMetrics().horizontalAdvance(text()),
        qMax(24, fontMetrics().height() + 4)};
}

bool ui::ToggleSwitch::hitButton(const QPoint& point) const
{
    return rect().contains(point);
}

void ui::ToggleSwitch::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const auto track = QStyle::visualRect(layoutDirection(), rect(), QRect(2, (height() - 18) / 2, 34, 18));
    const auto disabled = palette().color(QPalette::Disabled, QPalette::WindowText);
    const auto off = palette().color(QPalette::Disabled, QPalette::Text);
    const auto on = palette().color(QPalette::Accent);
    const auto mix = [&](int a, int b) { return qRound(a + (b - a) * position_); };
    const QColor fill(mix(off.red(), on.red()), mix(off.green(), on.green()), mix(off.blue(), on.blue()));
    const bool keyboard = hasFocus() && property("keyboardFocus").toBool();
    painter.setPen(keyboard ? QPen(on, 1.5) : QPen(Qt::NoPen));
    painter.setBrush(isEnabled() ? fill : disabled);
    painter.drawRoundedRect(track, 9, 9);
    painter.setPen(Qt::NoPen);
    painter.setBrush(isChecked() && on.lightness() > 150 ? palette().color(QPalette::Window) : QColor("#ffffff"));
    const auto travel = layoutDirection() == Qt::RightToLeft ? 1 - position_ : position_;
    painter.drawEllipse(QRectF(track.left() + 2 + 16 * travel, track.top() + 2, 14, 14));

    QStyleOptionButton option;
    initStyleOption(&option);
    const auto label = QStyle::visualRect(layoutDirection(), rect(), rect().adjusted(44, 0, 0, 0));
    if (!text().isEmpty())
        style()->drawItemText(&painter, label, QStyle::visualAlignment(layoutDirection(), Qt::AlignLeft | Qt::AlignVCenter)
            | Qt::TextShowMnemonic, option.palette, isEnabled(), text(), QPalette::WindowText);
}

void ui::installStyle()
{
    QApplication::setStyle(new ControlStyle);
}

void ui::setSystemFont()
{
    auto font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
    if (QFontDatabase::hasFamily(QStringLiteral("Malgun Gothic")))
        font.setFamily(QStringLiteral("Malgun Gothic"));
    font.setPointSizeF(9.5);
    QApplication::setFont(font);
    qApp->installEventFilter(new KeyboardFocus(qApp));
}

QPalette ui::editorPalette(bool dark)
{
    const auto& c = dark ? Dark : Light;
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(c.main));
    palette.setColor(QPalette::Base, QColor(c.surface));
    palette.setColor(QPalette::AlternateBase, QColor(c.sidebar));
    palette.setColor(QPalette::Button, QColor(c.surface));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::HighlightedText})
    {
        palette.setColor(role, QColor(c.text));
        palette.setColor(QPalette::Disabled, role, QColor(c.disabled));
    }
    palette.setColor(QPalette::Mid, QColor(c.border));
    palette.setColor(QPalette::PlaceholderText, QColor(c.muted));
    palette.setColor(QPalette::Highlight, QColor(c.selection));
    palette.setColor(QPalette::Accent, QColor(c.accent));
    return palette;
}

void ui::applyTheme(QWidget& window, bool dark)
{
    const auto& c = dark ? Dark : Light;
    QApplication::setPalette(editorPalette(dark));
    qApp->setStyleSheet(QStringLiteral(R"(
QMainWindow, QStackedWidget, QDialog, QMessageBox { background: %1; color: %5; }
QMessageBox QLabel { color: %5; padding: 3px 5px; }
QMessageBox QPushButton { min-width: 82px; padding: 6px 12px; }
QMessageBox QPushButton:default { border-color: %8; background: %7; }
QToolTip { background: %3; color: %5; border: 1px solid %4; border-radius: 6px; padding: 5px 8px; }
#surface, #sidebar, #deviceRail, #deviceList { background: %2; }
#deviceRail { border-right: 1px solid %4; }
#deviceHeader { background: %3; border-bottom: 1px solid %4; }
#presetStrip { background: transparent; }
#nodeScroll, #nodeContainer { background: %1; border: none; }
QLabel#brand { font-size: 12pt; font-weight: 700; }
QLabel#sectionTitle { font-weight: 600; font-size: 10pt; }
QLabel#nodeCount { background: %2; color: %6; font-size: 9pt; font-weight: 600; padding: 2px 6px; border-radius: 6px; }
QWidget#node QWidget#filterCard { background: %1; border: 1px solid %4; border-radius: 8px; }
QLabel#deviceName { font-size: 14pt; font-weight: 700; }
QLabel#deviceType { background: %7; color: %8; font-size: 9pt; font-weight: 600; padding: 4px 9px; border-radius: 6px; }
QLabel#defaultDevice { color: %8; font-weight: 600; font-size: 8.5pt; }
QLabel#emptyNodes { color: %6; border: 1px dashed %4; padding: 30px 8px; border-radius: 10px; }
QPushButton#openStudio { padding: 5px 15px; background: %8; color: %1; border: none; font-weight: 600; }
QPushButton#openStudio:hover, QPushButton#openStudio[keyboardFocus=true] { background: %9; }
QPushButton#openStudio:disabled { background: %4; color: %10; }
QPushButton#manageDevices { min-height: 24px; }
QToolButton#preferences { padding: 5px 10px; font-weight: 600; }
QComboBox#presetPicker { background: %1; font-weight: 600; border-radius: 7px; }
QComboBox#presetPicker:hover, QComboBox#presetPicker[keyboardFocus=true] { border-color: %8; }
QToolButton#cycleAction { border: 1px solid %4; padding: 0 9px; border-radius: 7px; min-height: 30px; }
QPushButton#shortcutInput { background: %1; min-height: 24px; font-weight: 600; }
QPushButton#shortcutInput:hover, QPushButton#shortcutInput:checked, QPushButton#shortcutInput[keyboardFocus=true] { background: %7; border-color: %8; }
QPushButton#shortcutInput:checked { color: %8; }
QToolButton#addNode { border: 1px solid %4; padding: 4px 10px; border-radius: 7px; min-height: 22px; }
QToolButton#addNode { background: %3; font-weight: 600; }
QToolButton#addNode::menu-indicator, QToolButton#presetAction::menu-indicator { image:none; }
QToolButton#addNode:hover, QToolButton#addNode[keyboardFocus=true], QToolButton#cycleAction:hover { background: %7; border-color: %8; }
#surface { border-bottom: 1px solid %4; }
#studioHeader { background: %2; border-bottom: 1px solid %4; }
#studioBottomBar { background: %2; border-top: 1px solid %4; }
#studioPlotCard, #studioInspector, #studioMeterRail { background: %3; border: 1px solid %4; border-radius: 10px; }
#commentNode { background: %2; border-radius: 8px; }
#commentText { background: transparent; border: none; }
QToolButton[captionButton=true] { border-radius: 0; padding: 0; }
QToolButton[captionButton=true]:hover { background: %13; }
QToolButton#captionClose:hover, QToolButton#captionClose:pressed { background: %11; color: #FFFFFF; }
QPushButton#vstSettings, QPushButton#primaryAction { background: %7; color: %8; border-color: %8; font-weight: 600; }
QPushButton#vstSettings:hover, QPushButton#primaryAction:hover { border-color: %9; background: %7; }
QPushButton#primaryAction:disabled, QPushButton#vstSettings:disabled { background: %2; color: %10; border-color: %4; font-weight: 400; }
QLabel#vstPath { color: %6; }
QLabel[pill=true] { background: %2; border: 1px solid %4; border-radius: 9px; padding: 2px 9px; color: %6; font-size: 8.5pt; }
QLabel[statusBadge=true] { background: %7; color: %8; border-radius: 8px; padding: 2px 8px; font-weight: 600; font-size: 8.5pt; }
#sidebar { border: none; }
QPushButton:pressed, QToolButton:pressed, QToolButton:checked { background: %13; color: %5; }
#node { background: %3; border: 1px solid %4; border-radius: 10px; }
#filterCard { background: %3; border: 1px solid %4; border-radius: 10px; }
QGroupBox { background: %3; border: 1px solid %4; border-radius: 10px; margin-top: 18px; padding: 12px 10px 10px 10px; font-weight: 600; }
QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 10px; padding: 0 6px; color: %5; }
QSplitter::handle { background: transparent; }
QSplitter::handle:vertical { height: 6px; }
QSplitter::handle:horizontal { width: 6px; }
QSplitter::handle:hover { background: %7; border-radius: 3px; }
QTableWidget { background: %3; alternate-background-color: %2; border: 1px solid %4; border-radius: 10px; gridline-color: transparent; outline: none; }
QTableWidget::item { padding: 2px 6px; border: none; }
QTableWidget::item:selected { background: %7; color: %5; }
QHeaderView::section { background: %2; color: %6; border: none; border-bottom: 1px solid %4; padding: 5px 8px; font-weight: 600; font-size: 8.5pt; }
QLabel[nodeTitle=true] { font-size: 10pt; font-weight: 600; }
QLabel[nodeTitle=true][inactive=true] { color: %6; }
QLabel[heading=true] { font-size: 11pt; font-weight: 600; }
QLabel[muted=true] { color: %6; }
QPushButton, QComboBox, QLineEdit, QAbstractSpinBox {
    padding: 4px 10px; min-height: 21px; border: 1px solid %4; border-radius: 9px; background: %3; color: %5;
}
QComboBox::drop-down { width: 25px; border: none; }
QComboBox::down-arrow { image: url(:/theme/arrow-down.png); width: 9px; height: 5px; }
QComboBox[parameterLabel=true], QLabel[parameterLabel=true] {
    background: transparent; border: none; min-height: 20px; padding: 0; color: %5;
}
QComboBox[parameterLabel=true]::drop-down { width: 14px; }
QComboBox[parameterLabel=true]::down-arrow { image: url(:/theme/arrow-down.png); width: 7px; height: 4px; }
QComboBox[parameterLabel=true]::down-arrow:disabled { image: none; }
QComboBox[parameterLabel=true]:hover, QComboBox[parameterLabel=true][keyboardFocus=true] { color: %8; }
QAbstractSpinBox::up-button, QAbstractSpinBox::down-button {
    subcontrol-origin: border; width: 18px; border: none; background: transparent;
}
QAbstractSpinBox::up-button:hover, QAbstractSpinBox::down-button:hover { background: %7; }
QAbstractSpinBox::up-arrow { image: url(:/theme/arrow-up.png); width: 8px; height: 5px; }
QAbstractSpinBox::down-arrow { image: url(:/theme/arrow-down.png); width: 8px; height: 5px; }
QToolButton { border: 1px solid transparent; border-radius: 9px; padding: 3px 6px; }
QToolButton#presetAction { min-width: 30px; min-height: 30px; padding: 0; border: 1px solid %4; border-radius: 7px; }
QToolButton#presetSave { min-height: 30px; min-width: 44px; padding: 0 24px 0 7px; border: 1px solid %4; border-radius: 7px; }
QToolButton#presetSave::menu-button { width: 19px; border-left: 1px solid %4; }
QToolButton#presetSave::menu-arrow { image: url(:/theme/arrow-down.png); width: 7px; height: 4px; }
QToolButton[nodeControl=true] { padding: 2px; min-width: 22px; min-height: 22px; }
QToolButton#nodeHelp:hover, QToolButton#nodeHelp:pressed { background: transparent; }
QToolButton[nodeControl=true]::menu-indicator { image: none; width: 0; }
QPushButton:hover, QToolButton:hover, QComboBox:hover { background: %7; }
QPushButton:disabled, QCheckBox:disabled { color: %10; }
QPushButton[keyboardFocus=true], QToolButton[keyboardFocus=true], QComboBox[keyboardFocus=true], QLineEdit[keyboardFocus=true], QDoubleSpinBox[keyboardFocus=true] {
    background: %7;
}
QListWidget, QTreeWidget, QPlainTextEdit, QScrollArea { border: 1px solid transparent; }
QAbstractItemView { outline: none; }
QAbstractItemView[keyboardFocus=true]::item:focus { background: %13; }
QPlainTextEdit[keyboardFocus=true] { background: %7; }
QListWidget#devices { background: %2; border:none; outline: none; }
QListWidget::item { padding: 6px 9px; border-radius: 11px; }
QListWidget#devices::item { padding: 0; border-radius: 8px; border: 1px solid transparent; }
QListWidget#devices::item:hover { background: %13; }
QListWidget#devices::item:selected { background: %7; border: 1px solid %7; }
QListWidget#devices[keyboardFocus=true]::item:selected { border-color: %8; }
QToolButton#devicePower {
    background: %3; border: 1px solid %4; border-radius: 14px; padding: 0;
}
QToolButton#devicePower:checked { background: %12; border: 1px solid %12; }
QToolButton#devicePower:hover, QToolButton#devicePower[keyboardFocus=true] { border: 1px solid %8; }
QListWidget::item:selected, QTreeWidget::item:selected { background: %7; color: %5; }
QMenu::item:selected, QComboBox QAbstractItemView::item:selected { background: %13; color: %5; }
QListWidget::item:hover { background: %7; }
QTabWidget::pane { border: 0; }
QTabBar::tab { padding: 7px 13px; margin: 4px 2px; border: 1px solid transparent;
    border-radius: 12px; color: %6; }
QTabBar::tab:selected { color: %8; background: %7; }
QTabBar::tab:hover { background: %7; }
QTabBar[keyboardFocus=true]::tab:focus { background: %7; }
QCheckBox { outline: none; spacing: 7px; }
QCheckBox::indicator { width: 18px; height: 18px; border: 1px solid %6; border-radius: 5px; }
QCheckBox::indicator:checked { background: %12; image: url(:/theme/check.png); }
QMenu { background: %3; border: 1px solid %4; border-radius: 10px; padding: 5px; }
QMenu::item { border-radius: 8px; padding: 5px 16px; }
QComboBox QAbstractItemView { background: %3; border: 1px solid %4; border-radius: 8px;
    selection-background-color: %13; selection-color: %5; padding: 4px; }
QSlider::groove:horizontal { height: 5px; background: %4; border-radius: 2px; }
QSlider::handle:horizontal { width: 15px; margin: -5px 0; border: 1px solid %8; border-radius: 8px; background: %3; }
QSlider:focus::handle:horizontal { background: %7; }
QScrollBar:vertical { width: 9px; background: transparent; margin: 2px; }
QScrollBar:horizontal { height: 9px; background: transparent; margin: 2px; }
QScrollBar::handle { background: %6; border-radius: 3px; min-height: 24px; min-width: 24px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)").arg(c.main, c.sidebar, c.surface, c.border, c.text, c.muted, c.selection, c.accent, c.accentHover, c.disabled, c.danger, c.power, c.menuHover));
    const auto colors = QApplication::palette();
    updateCaption(window, colors);
    for (auto* widget : QApplication::topLevelWidgets())
        if (widget->isVisible() && qobject_cast<QDialog*>(widget)) updateCaption(*widget, colors);
}
