#include "InlineEditor.h"

#include <cfloat>
#include <cmath>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QCoreApplication>
#include <QTranslator>
#include <QHash>
#include <QJsonArray>
#include <QRegularExpression>

#include "Editor/guis/BiQuadFilterGUI.h"
#include "Editor/guis/DelayFilterGUI.h"
#include "Editor/guis/GraphicEQFilterGUI.h"
#include "Editor/guis/PreampFilterGUI.h"
#ifdef Q_OS_WIN
#include "Editor/guis/VSTPluginFilterGUI.h"
#include "helpers/StringHelper.h"
#include <cwchar>
#endif

namespace
{
using Handler = std::function<void(const QJsonObject&)>;

class EditorTranslation final : public QTranslator
{
public:
    using QTranslator::QTranslator;
    QString translate(const char* context, const char* source, const char*, int) const override
    {
        static const QHash<QByteArray, QString> labels{
            {"Gain:", QStringLiteral("게인:")}, {"Gain", QStringLiteral("게인")},
            {"Preamplification:", QStringLiteral("프리앰프:")}, {"Delay:", QStringLiteral("지연:")},
            {"Time", QStringLiteral("시간")}, {"Samples", QStringLiteral("샘플")},
            {"Graphic EQ:", QStringLiteral("그래픽 EQ:")}, {"Freq.", QStringLiteral("주파수")},
            {"15-band", QStringLiteral("15밴드")}, {"31-band", QStringLiteral("31밴드")},
            {"variable", QStringLiteral("가변")}, {"Import", QStringLiteral("불러오기")},
            {"Export", QStringLiteral("저장")}, {"Invert response", QStringLiteral("응답 반전")},
            {"Normalize response", QStringLiteral("정규화")}, {"Reset response", QStringLiteral("초기화")},
            {"Peaking filter", QStringLiteral("피킹 필터")}, {"Low-pass filter", QStringLiteral("로우패스 필터")},
            {"High-pass filter", QStringLiteral("하이패스 필터")}, {"Band-pass filter", QStringLiteral("밴드패스 필터")},
            {"Low-shelf filter", QStringLiteral("로우 셸프 필터")}, {"High-shelf filter", QStringLiteral("하이 셸프 필터")},
            {"Notch filter", QStringLiteral("노치 필터")}, {"All-pass filter", QStringLiteral("올패스 필터")}
        };
        const QByteArray name(context);
        return name == "BiQuadFilterGUI" || name == "GraphicEQFilterGUI" ||
            name == "PreampFilterGUI" || name == "DelayFilterGUI" ? labels.value(source) : QString{};
    }
    bool isEmpty() const override { return false; }
};

void installEditorTranslation()
{
    static const auto installed = [] {
        return QCoreApplication::installTranslator(new EditorTranslation(QCoreApplication::instance()));
    }();
    Q_UNUSED(installed);
}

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
    installEditorTranslation();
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
    installEditorTranslation();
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

QWidget* ui::inlineVst(const QString& path, const QString& state, std::function<void(const QString&)> changed)
{
#ifdef Q_OS_WIN
    const auto parts = StringHelper::splitQuoted(state.toStdWString(), L' ');
    std::wstring chunk;
    std::unordered_map<std::wstring, float> params;
    for (size_t i = 0; i + 1 < parts.size(); i += 2)
        if (parts[i] == L"ChunkData") chunk = parts[i + 1];
        else params[parts[i]] = std::wcstof(parts[i + 1].c_str(), nullptr);
    auto* editor = new VSTPluginFilterGUI(VSTPluginLibrary::getInstance(path.toStdWString()), chunk, params);
    QObject::connect(editor, &IFilterGUI::updateModel, editor, [editor, changed = std::move(changed)] {
        QString command, parameters;
        editor->store(command, parameters);
        static const QRegularExpression prefix(R"re(\ALibrary +(?:"[^"]+"|[^ ]+)(?: +|\z))re");
        const auto match = prefix.match(parameters);
        if (match.hasMatch()) changed(parameters.mid(match.capturedEnd()));
    });
    return editor;
#else
    Q_UNUSED(path);
    Q_UNUSED(state);
    Q_UNUSED(changed);
    return nullptr;
#endif
}
