#pragma once

#include "Core/Config/ConfigImport.h"
#include "Core/Editing/NodeHistory.h"
#include <QColor>
#include <QList>
#include <QPointF>
#include <vector>

namespace ui
{
struct ComparisonSlot
{
    QString id, name, savedName;
    QJsonArray nodes, cleanNodes;
    QString cleanName;
    QJsonObject savedPreset;
    QColor color;
    NodeHistory history;
    bool visible{true};
    double manualGain{};
    bool modified() const { return nodes != cleanNodes || name != cleanName; }
};

struct ComparisonSession
{
    QList<ComparisonSlot> entries;
    QString selected, reference;
    bool original{};
    void selectInitial(bool powered, const QJsonArray& storedNodes) { original = !powered || storedNodes.isEmpty(); }
    ComparisonSlot& add(const QString& name, QJsonArray nodes, const QString& savedName = {});
    ComparisonSlot* find(const QString& id);
    bool remove(const QString& id);
    bool modified() const;
};

struct ComparisonEq
{
    QJsonArray filters;
    QJsonObject preamp;
    qsizetype preampPosition{};
    QJsonArray nodes() const;
    double preampGain() const;
};

ComparisonEq comparisonEq(const QJsonArray& nodes);
QString validateComparison(const QJsonArray& nodes);
QJsonArray comparisonForCommit(QJsonArray nodes);
QList<int> moveComparisonFilters(QJsonArray& filters, const QList<int>& rows, int insertion);
QJsonObject editComparisonFilter(QJsonObject filter, const QString& field, const QString& value);

struct ResponsePeak { double frequency{}, gain{}; bool valid{}; };
struct MatchEstimate { double gain{}, concentration{}; bool uncertain{true}; };
ResponsePeak maximumResponse(const std::vector<QPointF>& points, double offset);
MatchEstimate estimateMatch(const std::vector<double>& reference, const std::vector<double>& candidate);
bool needsClippingConfirmation(bool enabled, const ResponsePeak& peak);
}
