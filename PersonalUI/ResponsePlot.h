#pragma once
#include "ResponseCalculator.h"
#include <QJsonArray>
#include <QWidget>
#include <QPainterPath>
#include <QColor>
#include <functional>

class ResponsePlot : public QWidget
{
public:
    ResponsePlot(QJsonArray filters, QWidget* parent, bool graphic = false);
    void setFilters(const QJsonArray& filters) { if (filters_ != filters) { filters_ = filters; update(); } }
    struct Curve
    {
        QString name;
        QColor color;
        std::vector<QPointF> points;
        bool selected{};
    };
    void setComparison(QList<Curve> curves, double offset, int range, bool difference, bool clipping);
    static bool showComparisonRegions(qsizetype visibleCurves) { return visibleCurves == 2; }
    std::function<bool(QKeyEvent*)> keyAction;
    std::function<void()> gestureFinished;
    std::function<void(int, double, double)> pointMoved;
    std::function<void(double, double)> pointAdded;
    std::function<void(int)> pointDeleted;
    std::function<void(int)> pointEdited;
protected:
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;
    void paintEvent(QPaintEvent*) override;
private:
    void paintComparison(QPainter& painter, const QRectF& plot) const;
    void rebuildCurves(const QRectF& plot, int columns);
    int hit(QPointF) const;
    QPointF values(QPointF) const;
    QRectF axes() const;
    QPointF location(double hz, double db) const;
    QJsonArray filters_;
    QJsonArray plottedFilters_;
    ui::ResponseCalculator calculator_;
    std::vector<QPointF> selectedResponse_;
    QRectF plottedArea_;
    int plottedColumns_{};
    int plottedSelection_{-2};
    QList<QPointF> handles_;
    QPainterPath responseCurve_;
    QPainterPath selectedCurve_;
    QPointF dragStart_;
    QPointF dragLast_;
    QPointF original_;
    QList<Curve> curves_;
    double range_{24}, offset_{};
    bool comparison_{}, difference_{}, clipping_{};
    int selected_{-1};
    int moving_{-1};
    bool graphic_{};
};
