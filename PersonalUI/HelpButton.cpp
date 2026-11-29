#include "HelpButton.h"

#include <QFrame>
#include <QLabel>
#include <QPainter>
#include <QScreen>
#include <QShortcut>
#include <QVBoxLayout>
#include <algorithm>

ui::HelpButton::HelpButton(const QString& text) : help_(text)
{
    setObjectName("nodeHelp");
    setAccessibleName(QStringLiteral("노드 도움말"));
    setFocusPolicy(Qt::StrongFocus);
    setFixedSize(27, 27);
    iconTransition_.setStartValue(0.0);
    iconTransition_.setEndValue(1.0);
    iconTransition_.setDuration(160);
    connect(&iconTransition_, &QVariantAnimation::valueChanged, this, [this] { update(); });
    connect(this, &QToolButton::clicked, this, &HelpButton::showHelp);
}

bool ui::HelpButton::event(QEvent* event)
{
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave)
    {
        iconTransition_.setDirection(event->type() == QEvent::Enter ? QAbstractAnimation::Forward : QAbstractAnimation::Backward);
        if (iconTransition_.state() != QAbstractAnimation::Running) iconTransition_.start();
    }
    return QToolButton::event(event);
}

void ui::HelpButton::paintEvent(QPaintEvent* event)
{
    QToolButton::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawEllipse(QRectF(rect()).adjusted(6, 6, -6, -6));
    const auto mix = iconTransition_.currentValue().toDouble();
    painter.setOpacity(1 - mix);
    painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("i"));
    painter.setOpacity(mix);
    painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("?"));
}

void ui::HelpButton::showHelp()
{
    auto* popup = new QFrame(this, Qt::Popup | Qt::FramelessWindowHint);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setAccessibleName(accessibleName());
    popup->setAutoFillBackground(true);
    popup->setFrameShape(QFrame::StyledPanel);
    auto* layout = new QVBoxLayout(popup);
    layout->setContentsMargins(12, 10, 12, 10);
    auto* label = new QLabel(help_, popup);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setFixedWidth(std::min(300, std::max(80, screen()->availableGeometry().width() - 30)));
    layout->addWidget(label);
    popup->adjustSize();
    auto area = screen()->availableGeometry();
    const auto bounds = area.intersected(window()->frameGeometry());
    if (bounds.width() >= popup->width() && bounds.height() >= popup->height()) area = bounds;
    auto target = mapToGlobal(QPoint(0, height() + 4));
    if (target.y() + popup->height() > area.bottom()) target.setY(mapToGlobal(QPoint(0, -popup->height() - 4)).y());
    target.setX(std::clamp(target.x(), area.left(), std::max(area.left(), area.right() - popup->width() + 1)));
    target.setY(std::clamp(target.y(), area.top(), std::max(area.top(), area.bottom() - popup->height() + 1)));
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), popup);
    connect(escape, &QShortcut::activated, popup, &QWidget::close);
    auto* animation = new QVariantAnimation(popup);
    animation->setDuration(170);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    connect(animation, &QVariantAnimation::valueChanged, popup, [popup, target, area](const QVariant& value) {
        const auto progress = value.toDouble();
        popup->setWindowOpacity(progress);
        popup->move(target.x(), std::max(area.top(), target.y() - qRound(5 * (1 - progress))));
    });
    popup->setWindowOpacity(0);
    popup->move(target);
    popup->show();
    animation->start();
}
