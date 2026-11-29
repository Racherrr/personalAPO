#pragma once
#include <QJsonArray>
#include <QWidget>
#include <functional>

class ResponsePlot : public QWidget
{
public:
    ResponsePlot(QJsonArray filters, QWidget* parent, bool graphic = false);
    void setFilters(const QJsonArray& filters) { if (filters_ != filters) { filters_ = filters; update(); } }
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
    int hit(QPointF) const;
    QPointF values(QPointF) const;
    QRectF axes() const;
    QPointF location(double hz, double db) const;
    QJsonArray filters_;
    QPointF dragStart_;
    QPointF dragLast_;
    QPointF original_;
    double range_{12};
    int selected_{-1};
    int moving_{-1};
    bool graphic_{};
};
