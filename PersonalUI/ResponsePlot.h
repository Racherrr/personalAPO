#pragma once
#include <QJsonArray>
#include <QWidget>
#include <functional>

class ResponsePlot : public QWidget
{
public:
    ResponsePlot(QJsonArray filters, QWidget* parent, bool graphic = false);
    std::function<void(int, double, double)> pointMoved;
protected:
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void paintEvent(QPaintEvent*) override;
private:
    QJsonArray filters_;
    int moving_{-1};
    bool graphic_{};
};
