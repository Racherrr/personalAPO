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
        const auto accent = palette.color(dial->state.testFlag(State_Enabled) ? QPalette::Accent : QPalette::Mid);
        const QRectF track(center.x() - radius, center.y() - radius, 2 * radius, 2 * radius);
        const auto angle = (225.0 - 270.0 * fraction) * 0.017453292519943295;
        const QPointF tick(std::cos(angle), -std::sin(angle));
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(dial->state.testFlag(State_MouseOver) ||
            (widget && widget->property("keyboardFocus").toBool()) ? palette.highlight() : palette.alternateBase());
        painter->drawEllipse(center, qMax(0.0, radius - 4), qMax(0.0, radius - 4));
        painter->setPen(QPen(palette.mid(), 2.5, Qt::SolidLine, Qt::RoundCap));
        painter->drawArc(track, 225 * 16, -270 * 16);
        painter->setPen(QPen(accent, 2.5, Qt::SolidLine, Qt::RoundCap));
        painter->drawArc(track, 225 * 16, qRound(-270 * 16 * fraction));
        painter->drawLine(center + tick * (radius * 0.42), center + tick * (radius - 5));
        painter->restore();
    }
};

class KeyboardFocus final : public QObject
{
public:
    using QObject::QObject;
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (auto* dial = qobject_cast<QDial*>(watched))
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
        painter->translate(rect.center());
        const qreal scale = qMin(rect.width(), rect.height()) / 24.0;
        painter->scale(scale, scale);
        painter->translate(-12, -12);
        const QColor color = QApplication::palette().color(
            mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active,
            mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::Text);
        painter->setPen(QPen(color, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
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
            painter->drawRoundedRect(QRectF(3, 4, 18, 13), 2, 2);
            painter->drawLine(8, 21, 16, 21);
            painter->drawLine(12, 17, 12, 21);
            break;
        case Glyph::more:
            for (int x : {6, 12, 18}) painter->drawPoint(QPoint(x, 12));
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

constexpr Colors Light{"#F7F5EF", "#EEECE6", "#FFFFFF", "#DAD8D2", "#252525", "#686B72",
    "#E5EFDF", "#4C8C45", "#3D7437", "#777A80", "#C83D43", "#39763A", "#EAE8E2"};
constexpr Colors Dark{"#313338", "#2B2D31", "#383A40", "#42444A", "#DBDEE1", "#A9AEB7",
    "#464D51", "#A6D4B8", "#8FC1A2", "#969BA5", "#C83D43", "#37664E", "#42444A"};
}

QIcon ui::glyph(Glyph symbol)
{
    return QIcon(new LineIcon(symbol));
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
    const auto off = palette().color(QPalette::Mid).darker(135);
    const auto on = palette().color(QPalette::Accent);
    const auto mix = [&](int a, int b) { return qRound(a + (b - a) * position_); };
    const QColor fill(mix(off.red(), on.red()), mix(off.green(), on.green()), mix(off.blue(), on.blue()));
    const bool keyboard = hasFocus() && property("keyboardFocus").toBool();
    painter.setPen(keyboard ? QPen(on, 1.5) : QPen(Qt::NoPen));
    painter.setBrush(isEnabled() ? fill : disabled);
    painter.drawRoundedRect(track, 9, 9);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#ffffff"));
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

void ui::applyTheme(QWidget& window, bool dark)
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
    palette.setColor(QPalette::Highlight, QColor(c.selection));
    palette.setColor(QPalette::Accent, QColor(c.accent));
    QApplication::setPalette(palette);
    qApp->setStyleSheet(QStringLiteral(R"(
QMainWindow, QStackedWidget, QDialog, QMessageBox { background: %1; color: %5; }
QToolTip { background: %3; color: %5; border: 1px solid %4; padding: 5px; }
#surface, #sidebar { background: %2; }
#surface { border: none; }
#commentNode { background: %2; border-radius: 8px; }
#commentText { background: transparent; border: none; }
QToolButton[captionButton=true] { border-radius: 0; padding: 0; }
QToolButton#captionClose:hover, QToolButton#captionClose:pressed { background: %11; }
QPushButton#vstSettings { background: %7; color: %8; }
QPushButton#vstSettings:hover { border-color: %9; }
QLabel#vstPath { color: %6; }
#sidebar { border-right: 1px solid %4; }
#nodeContainer { background: transparent; border: none; }
QPushButton:pressed, QToolButton:pressed, QToolButton:checked { background: %13; color: %5; }
#node { background: %3; border: 1px solid %4; border-radius: 10px; }
#filterCard { background: %2; border-radius: 8px; }
QLabel[nodeTitle=true] { font-weight: 600; }
QLabel[nodeTitle=true][inactive=true] { color: %6; }
QLabel[heading=true] { font-size: 11pt; font-weight: 600; }
QLabel[muted=true] { color: %6; }
QPushButton, QComboBox, QLineEdit, QAbstractSpinBox {
    padding: 4px 10px; min-height: 21px; border: 1px solid %4; border-radius: 9px; background: %3; color: %5;
}
QComboBox::drop-down { width: 25px; border: none; }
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
QToolButton#presetSave { min-height: 30px; min-width: 31px; padding: 0 16px 0 0; border: 1px solid %4; border-radius: 7px; }
QToolButton#presetSave::menu-button { width: 15px; border-left: 1px solid %4; }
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
QListWidget#devices { background: %2; outline: none; }
QListWidget::item { padding: 6px 9px; border-radius: 11px; }
QListWidget#devices::item { padding: 0; border-radius: 7px; }
QToolButton#devicePower {
    background: %13; border: 1px solid %4; border-radius: 7px; padding: 0;
}
QToolButton#devicePower:checked { background: %12; border: 1px solid %12; }
QToolButton#devicePower[keyboardFocus=true] { border: 1px solid %8; }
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
QStatusBar { border-top: 1px solid %4; color: %6; }
)").arg(c.main, c.sidebar, c.surface, c.border, c.text, c.muted, c.selection, c.accent, c.accentHover, c.disabled, c.danger, c.power, c.menuHover));
#ifdef Q_OS_WIN
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    const bool highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON);
    const BOOL immersive = dark && !highContrast;
    // Older Windows builds may reject this attribute. The native caption is the fallback.
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window.winId()), DWMWA_USE_IMMERSIVE_DARK_MODE,
        &immersive, sizeof(immersive));
#endif
}
