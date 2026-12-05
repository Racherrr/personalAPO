#pragma once
#include "Theme.h"
#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QGraphicsOpacityEffect>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPropertyAnimation>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#include <QtMath>
#include <algorithm>
#include <functional>
#include <optional>

namespace ui
{
class CommentText final : public QTextBrowser
{
public:
    explicit CommentText(const QString& text, QWidget* parent) : QTextBrowser(parent), original_(text)
    {
        setObjectName("commentText");
        setFrameShape(QFrame::NoFrame);
        setOpenLinks(false);
        setOpenExternalLinks(false);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        connect(document(), &QTextDocument::contentsChanged, this, [this] { fit(); });
        render();
    }
    std::function<void(const QString&)> saved;
    void finish()
    {
        if (isReadOnly() || !isVisible()) return;
        const auto next = toPlainText();
        if (next != original_ && saved) saved(next);
        original_ = next;
        render();
    }
protected:
    QVariant loadResource(int, const QUrl&) override { return {}; }
    void mouseDoubleClickEvent(QMouseEvent* event) override
    {
        if (isReadOnly() && event->button() == Qt::LeftButton) begin();
        else QTextBrowser::mouseDoubleClickEvent(event);
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if (isReadOnly() && (event->key() == Qt::Key_Return || event->key() == Qt::Key_F2))
        {
            begin();
            return;
        }
        if (!isReadOnly() && event->key() == Qt::Key_Escape)
        {
            render();
            return;
        }
        QTextBrowser::keyPressEvent(event);
    }
    void focusOutEvent(QFocusEvent* event) override
    {
        QTextBrowser::focusOutEvent(event);
        if (event->reason() != Qt::PopupFocusReason) finish();
    }
    void resizeEvent(QResizeEvent* event) override
    {
        QTextBrowser::resizeEvent(event);
        fit();
    }
private:
    void begin()
    {
        setReadOnly(false);
        setPlainText(original_);
        setFocus();
        moveCursor(QTextCursor::End);
    }
    void render()
    {
        setReadOnly(true);
        // Markdown has no HTML interpretation, and the browser denies all resources.
        document()->setMarkdown(original_.isEmpty() ? tr("더블클릭하여 주석 작성") : original_,
            QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) | QTextDocument::MarkdownNoHTML);
        fit();
    }
    void fit()
    {
        if (document()->textWidth() != viewport()->width()) document()->setTextWidth(viewport()->width());
        const int height = qMax(30, qCeil(document()->size().height()) + 3);
        if (height != minimumHeight()) setFixedHeight(height);
    }
    QString original_;
};

class AliasEdit final : public QLineEdit
{
protected:
    void focusOutEvent(QFocusEvent* event) override
    {
        QLineEdit::focusOutEvent(event);
        Q_EMIT editingFinished();
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape)
        {
            setProperty("cancelled", true);
            Q_EMIT editingFinished();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }
};

class NodePanel : public QWidget
{
public:
    NodePanel() { setAcceptDrops(true); }
    std::function<void(int, int)> moved;

    void dragRow(int row, const QPoint& pointer)
    {
        if (row < 0 || row >= layout()->count() || sourceRow_ >= 0) return;
        sourceRow_ = row;
        for (int i = 0; i < layout()->count(); ++i)
        {
            auto* item = layout()->itemAt(i)->widget();
            original_.append(item->geometry());
            widgets_.append(item);
        }
        auto* source = layout()->itemAt(row)->widget();
        auto* host = window();
        const QPoint origin = source->mapTo(host, QPoint{});
        const auto hotspot = source->mapFromGlobal(pointer);
        auto preview = source->grab();
        {
            QPainter painter(&preview);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(QPen(palette().color(QPalette::Accent), 2));
            painter.drawRoundedRect(QRectF(QPointF(1, 1), preview.deviceIndependentSize() - QSizeF(2, 2)), 8, 8);
        }
        auto* opacity = new QGraphicsOpacityEffect;
        opacity->setOpacity(1);
        source->setGraphicsEffect(opacity);
        auto* fade = new QPropertyAnimation(opacity, "opacity", source);
        fade->setDuration(100);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        fade->setEndValue(.14);
        fade->start(QAbstractAnimation::DeleteWhenStopped);

        const QPointer<NodePanel> guard(this);
        auto* drag = new QDrag(this);
        auto* mime = new QMimeData;
        mime->setData("application/x-personalapo-row", QByteArray::number(row));
        drag->setMimeData(mime);
        drag->setPixmap(preview);
        drag->setHotSpot(hotspot);
        const auto action = drag->exec(Qt::MoveAction);
        if (!guard) return;
        if (!sameRows())
        {
            for (const auto& motion : motions_)
                if (motion) { motion->stop(); motion->deleteLater(); }
            if (widgets_[row]) widgets_[row]->setGraphicsEffect(nullptr);
            motions_.clear();
            widgets_.clear();
            original_.clear();
            sourceRow_ = drop_ = -1;
            hover_ = -2;
            return;
        }
        const int insertion = action == Qt::MoveAction ? drop_ : -1;
        const bool changed = insertion >= 0 && insertion != row && insertion != row + 1;
        QPoint landing = origin;
        if (changed && insertion > row)
            landing.ry() += original_[insertion - 1].bottom() - original_[row].bottom();
        else if (changed)
            landing.ry() += original_[insertion].top() - original_[row].top();
        if (!changed) previewPositions(-1);
        else
        {
            for (const auto& motion : motions_)
                if (motion) { motion->stop(); motion->deleteLater(); }
            for (int i = 0; i < original_.size(); ++i)
                layout()->itemAt(i)->widget()->move(original_[i].topLeft());
            motions_.clear();
        }
        original_.clear();
        widgets_.clear();
        sourceRow_ = drop_ = -1;
        hover_ = -2;
        source->setGraphicsEffect(nullptr);
        if (changed && moved) moved(row, insertion);

        auto* ghost = new QLabel(host);
        ghost->setAttribute(Qt::WA_TransparentForMouseEvents);
        ghost->setPixmap(preview);
        ghost->resize(preview.deviceIndependentSize().toSize());
        ghost->move(host->mapFromGlobal(QCursor::pos()) - hotspot);
        ghost->raise();
        ghost->show();
        auto* settle = new QPropertyAnimation(ghost, "pos", ghost);
        settle->setDuration(180);
        settle->setEasingCurve(QEasingCurve::OutCubic);
        settle->setEndValue(landing);
        connect(settle, &QPropertyAnimation::finished, ghost, &QWidget::deleteLater);
        settle->start();
    }

protected:
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->source() == this && sourceRow_ >= 0)
            event->acceptProposedAction();
    }
    void dragMoveEvent(QDragMoveEvent* event) override
    {
        if (event->source() != this || sourceRow_ < 0) return;
        previewPositions(insertion(event->position().y()));
        event->acceptProposedAction();
    }
    void dragLeaveEvent(QDragLeaveEvent*) override { if (sourceRow_ >= 0) previewPositions(-1); }
    void dropEvent(QDropEvent* event) override
    {
        if (event->source() != this || sourceRow_ < 0) return;
        drop_ = insertion(event->position().y());
        event->acceptProposedAction();
    }
private:
    bool sameRows() const
    {
        if (layout()->count() != widgets_.size()) return false;
        for (int i = 0; i < widgets_.size(); ++i)
            if (!widgets_[i] || widgets_[i] != layout()->itemAt(i)->widget()) return false;
        return true;
    }
    int insertion(qreal y) const
    {
        int row = 0;
        while (row < original_.size() && y > original_[row].center().y()) ++row;
        return row;
    }
    void previewPositions(int to)
    {
        if (hover_ == to || !sameRows()) return;
        hover_ = to;
        const int spacing = static_cast<QVBoxLayout*>(layout())->spacing();
        const int step = original_[sourceRow_].height() + spacing;
        motions_.resize(original_.size());
        for (int i = 0; i < original_.size(); ++i)
        {
            if (i == sourceRow_) continue;
            auto* item = layout()->itemAt(i)->widget();
            QPoint goal = original_[i].topLeft();
            if (to >= 0 && i >= to && i < sourceRow_) goal.ry() += step;
            if (to >= 0 && i > sourceRow_ && i < to) goal.ry() -= step;
            if (motions_[i] && motions_[i]->endValue().toPoint() == goal && motions_[i]->state() == QAbstractAnimation::Running) continue;
            if (!motions_[i] && item->pos() == goal) continue;
            if (motions_[i])
            {
                motions_[i]->stop();
                motions_[i]->deleteLater();
            }
            auto* motion = new QPropertyAnimation(item, "pos", item);
            motions_[i] = motion;
            motion->setDuration(180);
            motion->setEasingCurve(QEasingCurve::OutCubic);
            motion->setEndValue(goal);
            motion->start(QAbstractAnimation::DeleteWhenStopped);
        }
    }
    int sourceRow_{-1};
    int drop_{-1};
    int hover_{-2};
    QList<QRect> original_;
    QList<QPointer<QWidget>> widgets_;
    QList<QPointer<QPropertyAnimation>> motions_;
};

class DragHandle : public QLabel
{
public:
    DragHandle(int row, NodePanel* source) : QLabel(source), row_(row), source_(source)
    {
        setFixedSize(24, 24);
        setAlignment(Qt::AlignCenter);
        setCursor(Qt::OpenHandCursor);
        setToolTip(QStringLiteral("끌어서 처리 순서 변경"));
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        ui::glyph(ui::Glyph::grip).paint(&painter, rect().adjusted(3, 3, -3, -3));
    }
    void mousePressEvent(QMouseEvent* event) override { start_ = event->position().toPoint(); }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!(event->buttons() & Qt::LeftButton) ||
            (event->position().toPoint() - start_).manhattanLength() < QApplication::startDragDistance()) return;
        source_->dragRow(row_, event->globalPosition().toPoint());
    }
private:
    int row_;
    NodePanel* source_;
    QPoint start_;
};
}
