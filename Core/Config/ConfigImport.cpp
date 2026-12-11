#include "ConfigImport.h"
#include "TrustedVst.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

QJsonArray ui::importNodes(const QByteArray& bytes)
{
    const QString text = QString::fromUtf8(bytes);
    QJsonArray nodes, filters;
    auto flush = [&] {
        if (!filters.isEmpty())
        {
            nodes.append(QJsonObject{{"kind", 1}, {"filters", filters}});
            filters = {};
        }
    };
    static const QRegularExpression command(R"(\A(#\s*)?([A-Za-z]+)(?:\s+[0-9]+)?\s*:\s*(.*?)\s*\z)");
    static const QRegularExpression filter(R"(\A(ON|OFF) (LPQ?|HPQ?|BP|NO|AP|PK|LSC?|HSC?)(?: ([-+.0-9eE]+) dB)? Fc ([-+.0-9eE]+) Hz(?: Gain ([-+.0-9eE]+) dB)?(?: (Q|BW Oct) ([-+.0-9eE]+))?\z)");
    static const QRegularExpression library(R"re(\ALibrary +(?:"([^"]+)"|([^ "]+))(.*)\z)re");
    const QStringList types{"LP", "HP", "BP", "NO", "AP", "PK", "LS", "HS"};
    const auto lines = text.split(u'\n');
    for (qsizetype i = 0; i < lines.size(); ++i)
    {
        auto line = lines[i];
        if (line.endsWith(u'\r')) line.chop(1);
        if (!line.isEmpty() && line.front() == QChar(0xfeff)) line.remove(0, 1);
        if (line == "# personalAPO markdown v1")
        {
            QStringList content;
            auto end = i + 1;
            for (; end < lines.size(); ++end)
            {
                auto part = lines[end];
                if (part.endsWith(u'\r')) part.chop(1);
                if (!part.startsWith("#| ")) break;
                content.append(part.mid(3));
            }
            if (!content.isEmpty() && end < lines.size() && lines[end].chopped(lines[end].endsWith(u'\r') ? 1 : 0) == "# personalAPO markdown end")
            {
                flush();
                nodes.append(QJsonObject{{"kind", 10}, {"text", content.join(u'\n')}});
                i = end;
                continue;
            }
        }
        line = line.trimmed();
        if (line.isEmpty()) continue;
        const auto match = command.match(line);
        const auto name = match.captured(2);
        const auto value = match.captured(3);
        const bool active = match.captured(1).isEmpty();
        if (name == "Filter")
        {
            const auto parsed = filter.match(value);
            if (parsed.hasMatch())
            {
                const auto type = parsed.captured(2);
                const auto base = type.left(2);
                const auto width = parsed.captured(7);
                const bool shelf = base == "LS" || base == "HS";
                int mode = 0;
                if (base == "PK") mode = parsed.captured(6) == "BW Oct" ? 1 : 0;
                else if (shelf) mode = parsed.hasCaptured(3) ? (type.endsWith('C') ? 1 : 0) : parsed.hasCaptured(7) ? (type.endsWith('C') ? 2 : 1) : 0;
                else if (base == "AP") mode = 0;
                else if (parsed.hasCaptured(7)) mode = 1;
                const double q = width.isEmpty() ? (parsed.hasCaptured(3) ? parsed.captured(3).toDouble() : shelf ? 0.9 : base == "NO" ? 30 : 0.7071067811865476) : width.toDouble();
                filters.append(QJsonObject{{"enabled", active && parsed.captured(1) == "ON"}, {"type", types.indexOf(base)},
                    {"hz", parsed.captured(4).toDouble()}, {"gain", parsed.captured(5).toDouble()}, {"q", q},
                    {"editorParameters", "ON " + value.section(' ', 1)}, {"sourceText", line},
                    {"editorState", QJsonObject{{"typeComboBox", QStringList{"PK","LP","HP","BP","LS","HS","NO","AP"}.indexOf(base)},
                        {"freqComboBox", shelf && !type.endsWith('C') && (parsed.hasCaptured(3) || parsed.hasCaptured(7)) ? 1 : 0},
                        {"qComboBox", mode}, {"freqSpinBox", parsed.captured(4).toDouble()}, {"gainSpinBox", parsed.captured(5).toDouble()}, {"qSpinBox", q}}}});
                continue;
            }
        }
        flush();
        QJsonObject node{{"sourceText", line}, {"enabled", active}};
        if (name == "Preamp" || name == "GraphicEQ" || name == "Delay")
        {
            node["kind"] = name == "Preamp" ? 0 : name == "GraphicEQ" ? 2 : 6;
            node["editorParameters"] = value;
        }
        else if (name == "Channel")
        {
            node["kind"] = 4;
            QJsonArray channels;
            if (value.compare("all", Qt::CaseInsensitive) != 0)
                for (const auto& channel : value.split(' ', Qt::SkipEmptyParts)) channels.append(channel);
            node["channels"] = channels;
        }
        else if (name == "Copy")
        {
            node["kind"] = 5;
            node["importedCopy"] = value;
            const auto equals = value.indexOf('=');
            const auto target = value.left(equals).trimmed();
            QJsonObject inputs;
            static const QRegularExpression term(R"(([+-]?)\s*(?:([0-9.eE+-]+)\*)?([A-Z]+))");
            if (equals > 0)
            {
                auto matches = term.globalMatch(value.mid(equals + 1));
                while (matches.hasNext())
                {
                    const auto match = matches.next();
                    const auto gain = match.captured(2).isEmpty() ? 1.0 : match.captured(2).toDouble();
                    inputs[match.captured(3)] = (match.captured(1) == "-" ? -gain : gain);
                }
                node["matrix"] = QJsonObject{{target, inputs}};
            }
        }
        else if (name == "Convolution")
        {
            node["kind"] = 7;
            node["referencePath"] = value;
        }
        else if (name == "Include")
        {
            node["kind"] = 9;
            node["includeReference"] = value;
            node["text"] = line;
        }
        else if (name == "VSTPlugin" && library.match(value).hasMatch())
        {
            const auto parsed = library.match(value);
            auto file = parsed.captured(1).isEmpty() ? parsed.captured(2) : parsed.captured(1);
            node["kind"] = 8;
            node["pluginFile"] = file.replace('\\', '/');
            node["pluginState"] = parsed.captured(3).trimmed();
            node["name"] = QFileInfo(file).completeBaseName();
        }
        else
        {
            node["kind"] = line.startsWith('#') && name.isEmpty() ? 10 : 11;
            node["text"] = line.startsWith('#') && name.isEmpty() ? line.mid(1).trimmed() : line;
            if (name.isEmpty()) node["kind"] = 10;
        }
        nodes.append(node);
    }
    flush();
    return nodes;
}

ui::ComparisonImport ui::importComparisonText(const QString& text)
{
    ComparisonImport result;
    if (text.size() > 256 * 1024)
    {
        result.errors.append(QStringLiteral("입력 텍스트가 너무 큽니다."));
        return result;
    }
    bool hasPreamp = false;
    const auto lines = text.split(u'\n');
    for (qsizetype i = 0; i < lines.size(); ++i)
    {
        auto line = lines[i].simplified();
        static const QRegularExpression alias(R"(\A((?:#\s*)?Filter(?: [0-9]+)?: (?:ON|OFF) )(?:PEQ|Modal)(?= ))");
        line.replace(alias, QStringLiteral("\\1PK"));
        if (line.isEmpty()) continue;
        const auto label = QStringLiteral("%1행 · ").arg(i + 1);
        const auto nodes = importNodes(line.toUtf8());
        if (nodes.size() != 1)
        {
            result.errors.append(label + QStringLiteral("APO 명령을 읽을 수 없습니다."));
            continue;
        }
        auto node = nodes.first().toObject();
        const int kind = node.value("kind").toInt(-1);
        if (kind != 0 && kind != 1)
        {
            const bool knownEq = line.startsWith("Filter") || line.startsWith("# Filter") ||
                line.startsWith("Preamp") || line.startsWith("# Preamp");
            result.errors.append(label + (knownEq ? QStringLiteral("Filter 또는 Preamp 구문을 확인하세요.") :
                QStringLiteral("이 비교 창에서 지원하지 않는 명령입니다. 일반 편집기에서 원문을 보존하세요.")));
            continue;
        }
        if (kind == 0 && hasPreamp)
        {
            result.errors.append(label + QStringLiteral("Preamp는 한 개만 편집할 수 있습니다."));
            continue;
        }
        auto check = node;
        check["enabled"] = true;
        if (kind == 1)
        {
            auto filter = node.value("filters").toArray().first().toObject();
            const int type = filter.value("type").toInt();
            const auto params = filter.value("editorParameters").toString();
            if (filter.value("hz").toDouble() >= 24000)
            {
                result.errors.append(label + QStringLiteral("48 kHz 가정의 분석 범위를 넘는 필터입니다."));
                continue;
            }
            if ((type >= 5 && !params.contains(" Gain ")) ||
                ((type == 4 || type == 5) && !params.contains(" Q ") && !params.contains(" BW Oct ")))
            {
                result.errors.append(label + QStringLiteral("필수 Gain 또는 Q/BW가 누락되었습니다."));
                continue;
            }
            filter["enabled"] = true;
            check["filters"] = QJsonArray{filter};
        }
        const auto verified = prepareConfig({}, {}, "{00000000-0000-0000-0000-000000000001}", {check}, true);
        if (!verified.error.isEmpty())
        {
            result.errors.append(label + verified.error);
            continue;
        }
        hasPreamp |= kind == 0;
        result.nodes.append(node);
    }
    return result;
}

namespace
{
QJsonArray readIncludes(const QString& path, const QDir& root, qsizetype& remaining, QSet<QString>& stack, int depth)
{
    if (depth >= 8 || stack.contains(path)) return {};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > remaining) return {};
    const auto bytes = file.read(remaining + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() > remaining) return {};
    remaining -= bytes.size();
    stack.insert(path);
    auto nodes = ui::importNodes(bytes);
    for (qsizetype i = 0; i < nodes.size(); ++i)
    {
        auto node = nodes.at(i).toObject();
        if (node.value("kind").toInt() == 7)
        {
            auto reference = node.value("referencePath").toString();
            reference.replace('\\', '/');
            if (!reference.isEmpty() && QDir::isRelativePath(reference))
                node["referencePath"] = QDir::cleanPath(QFileInfo(path).absoluteDir().absoluteFilePath(reference));
            nodes.replace(i, node);
        }
        auto reference = node.value("includeReference").toString();
        if (node.value("kind").toInt() == 9 || node.value("kind").toInt() == 11)
        {
            node["sourceDirectory"] = QFileInfo(path).absolutePath();
            nodes.replace(i, node);
        }
        if (reference.isEmpty()) continue;
        if (reference.startsWith('"') && reference.endsWith('"')) reference = reference.mid(1, reference.size() - 2);
        reference.replace('\\', '/');
        if (!QDir::isRelativePath(reference)) continue;
        const auto referenced = QFileInfo(QFileInfo(path).absoluteDir().filePath(reference)).canonicalFilePath();
        const auto relative = root.relativeFilePath(referenced);
        if (referenced.isEmpty() || relative == ".." || relative.startsWith("../") || !QDir::isRelativePath(relative)) continue;
        auto children = readIncludes(referenced, root, remaining, stack, depth + 1);
        if (!children.isEmpty())
        {
            node["referencePath"] = referenced;
            const auto child = children.first().toObject().value("sourceBytes").toString();
            node["includeSourceBytes"] = child;
            node["includeDraft"] = QString::fromUtf8(QByteArray::fromBase64(child.toLatin1()));
            children.removeFirst();
            node["includeNodes"] = children;
            nodes.replace(i, node);
        }
    }
    stack.remove(path);
    nodes.prepend(QJsonObject{{"kind", 11}, {"name", QFileInfo(path).fileName()}, {"enabled", false},
        {"sourcePath", path}, {"sourceBytes", QString::fromLatin1(bytes.toBase64())}});
    return nodes;
}
}

QJsonArray ui::importFile(const QString& path)
{
    qsizetype remaining = 2 * 1024 * 1024;
    QSet<QString> stack;
    const QFileInfo file(QFileInfo(path).canonicalFilePath());
    if (!file.isFile()) return {};
    return readIncludes(file.filePath(), file.absoluteDir(), remaining, stack, 0);
}

QJsonObject ui::builtinPresets()
{
    const QStringList names{QStringLiteral("스피커 기본"), QStringLiteral("스피커 대체"), QStringLiteral("이어폰 기본"),
        QStringLiteral("공간감 보정"), QStringLiteral("마이크 기본")};
    const QStringList files{"test", "speaker", "earphone", "space_enhance", "mic"};
    QJsonObject presets;
    for (qsizetype i = 0; i < names.size(); ++i)
    {
        QFile file(":/defaults/defaults/" + files.at(i) + ".txt");
        if (!file.open(QIODevice::ReadOnly)) continue;
        const auto bytes = file.readAll();
        presets.insert(names.at(i), QJsonObject{{"nodes", importNodes(bytes)},
            {"sourceBytes", QString::fromLatin1(bytes.toBase64())},
            {"sourceEnabled", i == 0 || i == 4}});
    }
    return presets;
}

ui::ConfigResult ui::exportPresetText(const QJsonObject& preset, const QString& destination)
{
    const auto source = preset.value("sourcePath").toString();
    const auto base = source.isEmpty() ? QFileInfo(installedConfigPath()).absolutePath() : QFileInfo(source).absolutePath();
    const auto target = QFileInfo(destination).absoluteDir();
    const QString sample = "{00000000-0000-0000-0000-000000000001}";
    QByteArray bytes;
    const auto append = [&](QByteArray line, bool enabled) {
        while (line.endsWith('\n')) line.chop(1);
        if (line.isEmpty()) return;
        for (const auto& item : line.split('\n'))
            bytes += (!enabled && !item.trimmed().startsWith('#') ? "# " + item : item) + '\n';
    };
    for (const auto& value : preset.value("nodes").toArray())
    {
        auto node = value.toObject();
        const auto kind = node.value("kind").toInt(-1);
        const bool enabled = node.value("enabled").toBool(true);
        if (kind == 10)
        {
            bytes += "# personalAPO markdown v1\n";
            auto normalized = node.value("text").toString();
            normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n').replace(QChar::Null, u' ');
            for (const auto& line : normalized.split(u'\n')) bytes += "#| " + line.toUtf8() + '\n';
            bytes += "# personalAPO markdown end\n";
            continue;
        }
        if (kind == 8)
        {
            auto path = node.value("pluginFile").toString();
            const auto state = node.value("pluginState").toString();
            if (path.isEmpty() && !enabled) continue;
            if (path.isEmpty() || path.contains('"') || path.contains('\r') || path.contains('\n') ||
                path.contains(QChar::Null) || !validPluginState(state))
                return {QStringLiteral("Invalid VST plug-in path or state."), {}};
            append(("VSTPlugin: Library \"" + QDir::toNativeSeparators(path) + '"' +
                (state.isEmpty() ? QString{} : ' ' + state)).toUtf8(), enabled);
            continue;
        }
        if (kind == 11 || kind == 9)
        {
            auto text = node.value("text").toString();
            if (text.isEmpty()) text = node.value("sourceText").toString();
            const auto oldBase = node.value("sourceDirectory").toString(base);
            static const QRegularExpression pathCommand(R"(\A\s*(#\s*)?(Include|Convolution)\s*:\s*(.+)\z)");
            const auto match = pathCommand.match(text);
            if (match.hasMatch())
            {
                auto path = match.captured(3).trimmed();
                const bool quoted = path.startsWith('"') && path.endsWith('"');
                if (quoted) path = path.mid(1, path.size() - 2);
                path.replace('\\', '/');
                if (QDir::isRelativePath(path) && QDir(oldBase) != target)
                {
                    const auto resolved = QDir::cleanPath(QDir(oldBase).absoluteFilePath(path));
                    text = match.captured(1) + match.captured(2) + ": " + QDir::toNativeSeparators(target.relativeFilePath(resolved));
                }
            }
            append(text.toUtf8(), enabled);
            continue;
        }
        if (kind == 7)
        {
            const auto path = node.value("referencePath").toString();
            if (path.contains('\n') || path.contains('\r') || path.contains(QChar::Null))
                return {QStringLiteral("Invalid convolution path."), {}};
            if (!path.isEmpty()) append(("Convolution: " + QDir::toNativeSeparators(path)).toUtf8(), enabled);
            continue;
        }
        node["enabled"] = true;
        const auto emitNode = [&](const QJsonObject& entry, bool active) {
            const auto output = prepareConfig({}, {}, sample, {entry}, true);
            if (!output.error.isEmpty()) return output.error;
            append(inspectManagedConfig(output.bytes).blocks.value(sample).commands, active);
            return QString{};
        };
        if (kind == 1 || kind == 3)
        {
            for (const auto& filterValue : node.value("filters").toArray())
            {
                auto filter = filterValue.toObject();
                const bool active = enabled && filter.value("enabled").toBool(true);
                filter["enabled"] = true;
                auto individual = node;
                individual["filters"] = QJsonArray{filter};
                const auto error = emitNode(individual, active);
                if (!error.isEmpty()) return {error, {}};
            }
        }
        else
        {
            const auto error = emitNode(node, enabled);
            if (!error.isEmpty())
            {
                const auto sourceLine = node.value("sourceText").toString();
                if (sourceLine.isEmpty()) return {error, {}};
                append(sourceLine.toUtf8(), enabled);
            }
        }
    }
    return {{}, bytes};
}

bool ui::migrateLegacyVst(QJsonObject& document)
{
    bool changed = false;
    for (const auto& section : {"devices", "presets"})
    {
        auto collection = document.value(section).toObject();
        bool sectionChanged = false;
        for (auto item = collection.begin(); item != collection.end(); ++item)
        {
            auto entry = item.value().toObject();
            auto nodes = entry.value("nodes").toArray();
            bool entryChanged = false;
            for (qsizetype i = 0; i < nodes.size(); ++i)
            {
                auto node = nodes.at(i).toObject();
                const auto kind = node.value("kind").toInt(-1);
                if ((kind != 8 && kind != 11) || !node.value("pluginFile").toString().isEmpty()) continue;
                const auto original = node.value("text").toString();
                const auto converted = importNodes(original.toUtf8());
                const bool hasVst = std::any_of(converted.cbegin(), converted.cend(), [](const QJsonValue& value) {
                    return value.toObject().value("kind").toInt(-1) == 8;
                });
                if (!hasVst || (kind == 8 && converted.size() != 1)) continue;
                nodes.removeAt(i);
                for (qsizetype j = 0; j < converted.size(); ++j)
                {
                    auto replacement = converted.at(j).toObject();
                    if (converted.size() == 1 && !node.value("name").toString().isEmpty())
                        replacement["name"] = node.value("name");
                    if (j == 0)
                    {
                        for (const auto* name : {"sourcePath", "sourceBytes", "expanded"})
                            if (node.contains(name)) replacement[name] = node.value(name);
                        replacement["legacyVstText"] = original;
                    }
                    replacement["enabled"] = node.value("enabled").toBool(true) &&
                        replacement.value("enabled").toBool(true);
                    nodes.insert(i + j, replacement);
                }
                i += converted.size() - 1;
                entryChanged = true;
            }
            if (entryChanged)
            {
                entry["nodes"] = nodes;
                item.value() = entry;
                sectionChanged = true;
            }
        }
        if (sectionChanged)
        {
            document[section] = collection;
            changed = true;
        }
    }
    return changed;
}
