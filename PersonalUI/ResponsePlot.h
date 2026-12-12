#pragma once
#include "ResponseCalculator.h"
#include <QJsonArray>
#include <QWidget>
#include <QPainterPath>
#include <QPixmap>
#include <QColor>
#include <QTimer>
#include <QElapsedTimer>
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
    void setComparison(QList<Curve> curves, double editableGain, double preamp, bool difference, bool clipping);
    void setResponseEnabled(bool enabled);
    void setSampleRate(int rate);
    void setSelectedHandle(int row);
    void setSpectrum(int sampleRate, std::vector<float> bins);
    double gainRange() const { return range_; }
    static double automaticRange(double maxGain, double positivePeak, double baseline);
    std::function<void(int)> handleSelected;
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
    void setAutomaticRange(double required);
    void paintSpectrum(QPainter& painter, const QRectF& plot) const;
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
    QPixmap comparisonLayer_;
    QRectF comparisonArea_;
    double comparisonLayerRange_{};
    int plottedColumns_{};
    int plottedSelection_{-2};
    QList<QPointF> handles_;
    QPainterPath responseCurve_;
    QPainterPath selectedCurve_;
    QPointF dragLast_, dragTravel_;
    QPointF original_;
    QList<Curve> curves_;
    QTimer shrink_;
    QRectF dragAxes_;
    double range_{6}, pendingRange_{6}, comparisonGain_{}, comparisonPreamp_{};
    int spectrumRate_{}, responseRate_{48000};
    // Smoothed display samples on a logarithmic frequency grid, not raw FFT bins.
    std::vector<float> spectrum_;
    struct DisplayBand { double low, high; };
    std::vector<DisplayBand> spectrumBands_;
    std::vector<double> spectrumPower_, spectrumIntegral_;
    size_t spectrumBinCount_{};
    QElapsedTimer spectrumClock_;
    bool responseEnabled_{true};
    bool comparison_{}, difference_{}, clipping_{}, comparisonDirty_{};
    int selected_{-1};
    int moving_{-1};
    bool graphic_{};
};
