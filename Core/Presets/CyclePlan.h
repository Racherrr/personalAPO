#pragma once
#include "Core/Devices/ManagerClient.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

namespace ui
{
inline QJsonArray editableNodes(QJsonArray nodes)
{
    for (qsizetype i = 0; i < nodes.size(); ++i)
    {
        auto node = nodes.at(i).toObject();
        node.remove("expanded");
        nodes.replace(i, node);
    }
    return nodes;
}

// JSON null represents bypass, even if a preset is literally named EQ off.
inline QStringList cycleSteps(const QJsonObject& entry, const QJsonObject& presets)
{
    QStringList names;
    for (const auto& value : entry.value("cycle").toArray())
    {
        if (value.isNull() && !names.contains(QString{})) names.append(QString{});
        const auto name = value.toString();
        if (!name.isEmpty() && presets.value(name).toObject().value("nodes").isArray() && !names.contains(name))
            names.append(name);
    }
    if (!names.contains(QString{})) names.append(QString{}); // Legacy order.
    return names;
}

inline QStringList presetDisplayOrder(const QJsonObject& entry, const QJsonObject& library)
{
    auto source = entry;
    if (entry.contains("presetOrder")) source["cycle"] = entry.value("presetOrder");
    auto names = cycleSteps(source, library);
    const bool empty = names.size() == 1;
    for (const auto& item : library.keys())
        if (!item.isEmpty() && !names.contains(item)) names.append(item);
    if (empty) names.move(0, names.size() - 1);
    return names;
}

inline void renameCycleEntry(QJsonObject& entry, const QString& old, const QString& replacement)
{
    if (old.isEmpty()) return;
    for (const auto& field : {"cycle", "presetOrder"})
    {
        if (!entry.contains(field)) continue;
        auto order = entry.value(field).toArray();
        for (auto i = order.size(); i > 0; --i)
            if (order.at(i - 1).toString() == old)
            {
                if (replacement.isEmpty()) order.removeAt(i - 1);
                else order.replace(i - 1, replacement);
            }
        entry[field] = order;
    }
}

struct CyclePlan
{
    Endpoint output;
    QString name, error;
    qsizetype index{}, count{};
    bool enabled{};
    QJsonObject document;
};

inline CyclePlan planCycle(const QJsonObject& data, const ManagerSnapshot& snapshot)
{
    using namespace Qt::StringLiterals;
    CyclePlan plan;
    for (const auto& endpoint : snapshot.devices)
        if (endpoint.isDefault && endpoint.key.startsWith("O:"))
        {
            if (!plan.output.key.isEmpty()) { plan.error = u"기본 출력 장치가 여러 개입니다."_s; return plan; }
            plan.output = endpoint;
        }
    const auto id = plan.output.key;
    auto live = data.value("liveConfig").toObject();
    auto active = live.value("devices").toObject();
    auto devices = data.value("devices").toObject();
    auto entry = devices.value(id).toObject();
    const auto presets = data.value("presets").toObject();
    const auto order = cycleSteps(entry, presets);
    const auto current = entry.value("preset").toString();
    const auto saved = presets.value(current).toObject().value("nodes");
    if (id.isEmpty()) plan.error = u"기본 출력 장치를 확인하세요."_s;
    else if (order.size() <= 1) plan.error = u"장치 설정에서 프리셋 순환 순서를 지정하세요."_s;
    else if ((!current.isEmpty() && !saved.isArray()) ||
        editableNodes(entry.value("nodes").toArray()) != editableNodes(saved.toArray()))
        plan.error = u"편집 중인 초안을 먼저 저장하세요."_s;
    else
    {
        plan.count = order.size();
        const auto previous = !active.contains(id) ? order.indexOf(QString{}) :
            (current.isEmpty() ? -1 : order.indexOf(current));
        plan.index = (previous + 1) % plan.count;
        plan.enabled = !order.at(plan.index).isEmpty();
        if (plan.enabled)
        {
            plan.name = order.at(plan.index);
            entry["preset"] = plan.name;
            entry["nodes"] = presets.value(plan.name).toObject().value("nodes");
            active[id] = plan.name;
        }
        else
        {
            plan.name = u"EQ 꺼짐"_s;
            active.remove(id);
        }
        entry.remove("bundlePending");
        devices[id] = entry;
        live["devices"] = active;
        plan.document = data;
        plan.document["devices"] = devices;
        plan.document["liveConfig"] = live;
    }
    return plan;
}

QString commitCycle(CyclePlan& plan, const QJsonObject& previous, const QString& documentPath,
    const QString& snapshotPath);
}
