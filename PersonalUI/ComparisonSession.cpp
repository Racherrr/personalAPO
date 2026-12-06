#include "ComparisonSession.h"
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <map>
#include <limits>

using namespace Qt::StringLiterals;

namespace ui
{
ComparisonSlot& ComparisonSession::add(const QString& name, QJsonArray nodes, const QString& savedName)
{
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    static const QColor palette[] = {QColor("#007c87"), QColor("#b65527"), QColor("#7658c1"), QColor("#47813e"),
        QColor("#bf467a"), QColor("#306fd3"), QColor("#9c7623"), QColor("#487b75"), QColor("#a33c35"),
        QColor("#4e6a9d"), QColor("#80643e"), QColor("#744f73"), QColor("#5f881b"), QColor("#118264"),
        QColor("#343995"), QColor("#926077")};
    QColor color;
    for (const auto& candidate : palette)
        if (std::none_of(entries.cbegin(), entries.cend(), [&](const auto& row) { return row.color == candidate; }))
        {
            color = candidate;
            break;
        }
    if (!color.isValid()) color = palette[0];
    entries.append(ComparisonSlot{id, name, savedName, nodes, nodes, name, {}, color, {}});
    selected = id;
    original = false;
    if (reference.isEmpty()) reference = id;
    return entries.last();
}

ComparisonSlot* ComparisonSession::find(const QString& id)
{
    const auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& slot) { return slot.id == id; });
    return it == entries.end() ? nullptr : &*it;
}

bool ComparisonSession::remove(const QString& id)
{
    if (entries.size() <= 1) return false;
    for (qsizetype i = 0; i < entries.size(); ++i)
    {
        if (entries[i].id != id) continue;
        entries.removeAt(i);
        if (selected == id) selected = entries[qMin(i, entries.size() - 1)].id;
        if (reference == id) reference = entries.first().id;
        return true;
    }
    return false;
}

bool ComparisonSession::modified() const
{
    return std::any_of(entries.cbegin(), entries.cend(), [](const auto& slot) { return slot.modified(); });
}

ComparisonEq comparisonEq(const QJsonArray& nodes)
{
    ComparisonEq eq;
    for (const auto& value : nodes)
    {
        const auto node = value.toObject();
        if (node.value("kind").toInt(-1) == 0)
        {
            eq.preamp = node;
            eq.preampPosition = eq.filters.size();
        }
        else
            for (const auto& value : node.value("filters").toArray())
            {
                auto filter = value.toObject();
                const auto params = filter.value("editorParameters").toString();
                if (!params.isEmpty())
                {
                    const auto parsed = importNodes("Filter: " + params.toUtf8()).first().toObject().value("filters").toArray();
                    if (parsed.size() == 1)
                    {
                        const auto canonical = parsed.first().toObject();
                        for (const auto* field : {"type", "hz", "gain", "q", "editorState"}) filter[field] = canonical.value(field);
                    }
                }
                if (!node.value("enabled").toBool(true)) filter["enabled"] = false;
                eq.filters.append(filter);
            }
    }
    return eq;
}

QJsonArray ComparisonEq::nodes() const
{
    QJsonArray result, group;
    const auto flush = [&] {
        if (!group.isEmpty()) result.append(QJsonObject{{"kind", 1}, {"filters", group}});
        group = {};
    };
    for (qsizetype i = 0; i <= filters.size(); ++i)
    {
        if (!preamp.isEmpty() && i == qMin(preampPosition, filters.size()))
        {
            flush();
            result.append(preamp);
        }
        if (i < filters.size()) group.append(filters.at(i));
    }
    flush();
    return result;
}

double ComparisonEq::preampGain() const
{
    if (!preamp.value("enabled").toBool(true)) return 0;
    return preamp.contains("editorParameters") ?
        preamp.value("editorParameters").toString().section(u' ', 0, 0).toDouble() : preamp.value("gain").toDouble();
}

QString validateComparison(const QJsonArray& nodes)
{
    int preamps = 0;
    for (const auto& value : nodes)
    {
        const auto node = value.toObject();
        const auto kind = node.value("kind").toInt(-1);
        if (kind == 0 && ++preamps == 1 && !node.contains("text")) continue;
        if ((kind == 1 || kind == 3) && node.value("filters").isArray() && !node.contains("text")) continue;
        return u"비교 창에서는 Preamp 한 개와 독립된 Filter만 편집할 수 있습니다. 원래 설정은 일반 편집기에서 확인하세요."_s;
    }
    const auto eq = comparisonEq(nodes);
    if (eq.filters.size() > 256) return u"비교 창에서는 프리셋당 필터 256개까지 편집할 수 있습니다."_s;
    auto verified = eq;
    if (!verified.preamp.isEmpty()) verified.preamp["enabled"] = true;
    for (qsizetype i = 0; i < eq.filters.size(); ++i)
    {
        auto filter = eq.filters[i].toObject();
        const auto type = filter.value("type").toInt(-1);
        const auto params = filter.value("editorParameters").toString();
        const auto hz = filter.value("hz").toDouble();
        if (hz <= 0 || hz >= 24000 || type < 0 || type > 7)
            return u"48 kHz 응답을 계산할 수 없는 필터 주파수 또는 형식입니다."_s;
        if (!params.isEmpty() && ((type >= 5 && !params.contains(" Gain ")) ||
            ((type == 4 || type == 5) && !params.contains(" Q ") && !params.contains(" BW Oct "))))
            return u"필수 Gain 또는 Q/BW가 없는 필터입니다."_s;
        if (!params.isEmpty())
        {
            const auto reparsed = importNodes("Filter: " + params.toUtf8()).first().toObject().value("filters").toArray();
            if (reparsed.size() != 1) return u"필터 명령을 해석할 수 없습니다."_s;

        }
        filter["enabled"] = true;
        verified.filters.replace(i, filter);
    }
    return prepareConfig({}, {}, "{00000000-0000-0000-0000-000000000001}", verified.nodes(), true).error;
}

QJsonArray comparisonForCommit(QJsonArray nodes)
{
    const auto eq = comparisonEq(nodes);
    if (!eq.preamp.isEmpty() && eq.preampGain() == 0)
        for (qsizetype i = 0; i < nodes.size(); ++i)
            if (nodes.at(i).toObject().value("kind").toInt(-1) == 0)
            {
                nodes.removeAt(i);
                break;
            }
    return nodes;
}

QList<int> moveComparisonFilters(QJsonArray& filters, const QList<int>& rows, int insertion)
{
    if (rows.isEmpty() || insertion < 0 || insertion > filters.size() || rows.front() < 0 ||
        rows.back() >= filters.size() || std::adjacent_find(rows.cbegin(), rows.cend(), std::greater_equal<int>()) != rows.cend())
        return {};
    QJsonArray picked;
    for (const auto row : rows) picked.append(filters.at(row));
    for (auto it = rows.crbegin(); it != rows.crend(); ++it)
    {
        filters.removeAt(*it);
        if (*it < insertion) --insertion;
    }
    QList<int> selected;
    for (const auto& node : picked)
    {
        filters.insert(insertion, node);
        selected.append(insertion++);
    }
    return selected;
}

QJsonObject editComparisonFilter(QJsonObject filter, const QString& field, const QString& value)
{
    bool ok{};
    const auto n = value.toDouble(&ok);
    if (!ok || !std::isfinite(n)) return {};
    const auto text = QString::number(n, 'g', 17);
    auto params = filter.value("editorParameters").toString();
    if (params.isEmpty())
    {
        auto updated = filter;
        updated[field] = n;
        return updated;
    }
    const auto replace = [&](const QString& token) {
        const auto index = params.indexOf(token);
        if (index < 0) return false;
        const auto start = index + token.size();
        const auto end = params.indexOf(u' ', start);
        params.replace(start, end < 0 ? params.size() - start : end - start, text);
        return true;
    };
    if (field == "hz") replace(u" Fc "_s);
    else if (field == "gain") replace(u" Gain "_s);
    else if (!replace(u" Q "_s) && !replace(u" BW Oct "_s))
    {
        const auto slope = params.indexOf(u" dB Fc "_s);
        if (slope < 0) return {};
        const auto start = params.lastIndexOf(u' ', slope - 1) + 1;
        params.replace(start, slope - start, text);
    }
    const auto next = importNodes("Filter: " + params.toUtf8()).first().toObject().value("filters").toArray();
    if (next.size() != 1) return {};
    auto result = next.first().toObject();
    if (result.value(field).toDouble() != n) return {};
    result["enabled"] = filter.value("enabled").toBool(true);
    return result;
}

ResponsePeak maximumResponse(const std::vector<QPointF>& points, double offset)
{
    ResponsePeak peak{0, -std::numeric_limits<double>::infinity(), false};
    if (points.empty() || !std::isfinite(offset)) return peak;
    for (const auto& point : points)
    {
        if (!std::isfinite(point.y() + offset)) return {};
        if (point.y() + offset > peak.gain) peak = {point.x(), point.y() + offset, true};
    }
    return peak;
}

MatchEstimate estimateMatch(const std::vector<double>& reference, const std::vector<double>& candidate)
{
    if (reference.size() != candidate.size() || reference.size() < 2) return {};
    std::map<int, size_t> bins;
    for (size_t i = 0; i < reference.size(); ++i)
    {
        const auto delta = candidate[i] - reference[i];
        if (!std::isfinite(delta) || std::abs(delta) > 1000000) return {};
        ++bins[static_cast<int>(std::round(delta * 4))];
    }
    auto best = bins.begin();
    for (auto it = bins.begin(); it != bins.end(); ++it)
        if (it->second > best->second || (it->second == best->second && std::abs(it->first) < std::abs(best->first)))
            best = it;
    const double concentration = static_cast<double>(best->second) / reference.size();
    const bool rival = std::any_of(bins.cbegin(), bins.cend(), [&](const auto& bin) {
        return std::abs(bin.first - best->first) > 1 && bin.second * 2 >= best->second;
    });
    return {-best->first / 4.0, concentration, concentration < .5 || rival || reference.size() < 24};
}

bool needsClippingConfirmation(bool enabled, const ResponsePeak& peak)
{
    return enabled && peak.valid && peak.gain > 1e-8;
}
}
