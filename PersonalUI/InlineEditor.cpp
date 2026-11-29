#include "InlineEditor.h"

#include <cfloat>
#include <cmath>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QJsonArray>
#include <QRegularExpression>

#include "Editor/guis/BiQuadFilterGUI.h"
#include "Editor/guis/DelayFilterGUI.h"
#include "Editor/guis/GraphicEQFilterGUI.h"
#include "Editor/guis/PreampFilterGUI.h"

namespace
{
using Handler = std::function<void(const QJsonObject&)>;

void observe(IFilterGUI* widget, QJsonObject input, Handler changed,
    std::function<void(QJsonObject&, IFilterGUI*)> extra = {})
{
    QObject::connect(widget, &IFilterGUI::updateModel, widget,
        [widget, input = std::move(input), changed = std::move(changed), extra = std::move(extra)]() mutable {
        QString command, parameters;
        widget->store(command, parameters);
        if (input.value("editorParameters").toString() == parameters && input.contains("editorParameters")) return;
        input["editorParameters"] = parameters;
        if (input.contains("text") && !input.contains("legacyText")) input["legacyText"] = input.value("text");
        input.remove("text");
        if (extra) extra(input, widget);
        changed(input);
    }, Qt::QueuedConnection);
}

double initialNumber(const QJsonObject& node, const char* legacy)
{
    bool ok = false;
    const auto number = node.value("editorParameters").toString().section(' ', 0, 0).toDouble(&ok);
    return ok ? number : node.value(legacy).toDouble();
}

std::vector<FilterNode> graphicPoints(const QJsonObject& node)
{
    std::vector<FilterNode> points;
    if (node.contains("editorParameters"))
    {
        const QRegularExpression split("\\s+");
        for (const auto& line : node.value("editorParameters").toString().split(';', Qt::SkipEmptyParts))
        {
            const auto parts = line.trimmed().split(split);
            if (parts.size() != 2) return {};
            bool frequencyOk{}, gainOk{};
            const auto frequency = parts.at(0).toDouble(&frequencyOk);
            const auto gain = parts.at(1).toDouble(&gainOk);
            if (!frequencyOk || !gainOk || !std::isfinite(frequency) || frequency <= 0 || !std::isfinite(gain)) return {};
            points.emplace_back(frequency, gain);
        }
    }
    else
        for (const auto& value : node.value("points").toArray())
        {
            const auto point = value.toObject();
            const auto frequency = point.value("hz").toDouble();
            if (frequency > 0 && std::isfinite(frequency)) points.emplace_back(frequency, point.value("gain").toDouble());
        }
    return points;
}
}

QString ui::nodeSummary(const QJsonObject& node)
{
    const int kind = node.value("kind").toInt(-1);
    if (node.contains("editorParameters")) return node.value("editorParameters").toString().left(55);
    if (kind == 0 && !node.contains("text"))
        return QString::number(node.value("gain").toDouble()) + " dB";
    if (kind == 1) return QStringLiteral("필터 %1개").arg(node.value("filters").toArray().size());
    return node.value("text").toString().section('\n', 0, 0).left(55);
}

QWidget* ui::inlineEditor(const QJsonObject& node, const QString& configPath, Handler changed)
{
    if (node.contains("text") && !node.contains("editorParameters")) return nullptr;
    IFilterGUI* editor = nullptr;
    switch (node.value("kind").toInt(-1))
    {
    case 0: editor = new PreampFilterGUI(initialNumber(node, "gain")); break;
    case 2: editor = new GraphicEQFilterGUI(graphicPoints(node), configPath); break;
    case 6: editor = new DelayFilterGUI(initialNumber(node, "delayMs"),
                !node.value("editorParameters").toString().endsWith(" samples")); break;
    default: return nullptr;
    }
    observe(editor, node, std::move(changed));
    return editor;
}

QWidget* ui::inlineFilter(const QJsonObject& filter, Handler changed)
{
    const auto state = filter.value("editorState").toObject();
    const auto type = filter.value("type").toInt(BiQuad::PEAKING);
    auto* editor = new BiQuadFilterGUI(static_cast<BiQuad::Type>(qBound(0, type, 7)),
        filter.value("gain").toDouble(), filter.value("hz").toDouble(1000), filter.value("q").toDouble(1), false, false);
    const auto field = [editor](const char* name) { return editor->findChild<QDoubleSpinBox*>(name); };
    const auto combo = [editor](const char* name) { return editor->findChild<QComboBox*>(name); };
    if (!state.isEmpty())
    {
        combo("typeComboBox")->setCurrentIndex(state.value("typeComboBox").toInt());
        combo("freqComboBox")->setCurrentIndex(state.value("freqComboBox").toInt());
        combo("qComboBox")->setCurrentIndex(state.value("qComboBox").toInt());
        for (const auto name : {"freqSpinBox", "gainSpinBox", "qSpinBox"})
            field(name)->setValue(state.value(name).toDouble());
    }
    observe(editor, filter, std::move(changed), [field, combo](QJsonObject& output, IFilterGUI*) {
        QJsonObject options;
        for (const auto name : {"typeComboBox", "freqComboBox", "qComboBox"})
            options[name] = combo(name)->currentIndex();
        for (const auto name : {"freqSpinBox", "gainSpinBox", "qSpinBox"})
            options[name] = field(name)->value();
        output["editorState"] = options;
        output["hz"] = field("freqSpinBox")->value();
        output["gain"] = field("gainSpinBox")->value();
        output["q"] = field("qSpinBox")->value();
        output["type"] = combo("typeComboBox")->currentData().toInt();
    });
    return editor;
}
