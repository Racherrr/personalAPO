#include "../Core/Config/ApoConfig.h"
#include "../Core/Config/ConfigImport.h"
#include "../Core/Config/TrustedVst.h"
#include "../Core/Presets/PresetStore.h"
#include "../Core/Presets/CyclePlan.h"
#include "../Core/Settings/SettingsStore.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
#define require(condition) do { if (!(condition)) { std::fprintf(stderr, "Failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (false)
    for (int i = 1; i < argc; ++i) require(ui::isVst2X64File(QString::fromLocal8Bit(argv[i])));
    require(!ui::isVst2X64File(QStringLiteral("missing-test-plugin.dll")));
    {
        const QJsonArray a{QJsonObject{{"kind", 1}}}, b{QJsonObject{{"kind", 2}}};
        const QJsonObject library{{"A", QJsonObject{{"nodes", a}}}, {"B", QJsonObject{{"nodes", b}}}};
        QJsonObject output{{"preset", "A"}, {"nodes", QJsonArray{QJsonObject{{"kind", 1}, {"expanded", true}}}},
            {"cycle", QJsonArray{"A", "missing", "A", "B"}}, {"apps", QJsonObject{{"example", "A"}}}};
        const QJsonObject other{{"preset", "B"}, {"nodes", b}, {"cycle", QJsonArray{"B"}}};
        const QJsonObject devices{{"O:one", output}, {"O:two", other}, {"I:mic", other}};
        const QJsonObject active{{"O:one", "A"}, {"O:two", "B"}, {"I:mic", "B"}};
        QJsonObject document{{"presets", library}, {"devices", devices},
            {"liveConfig", QJsonObject{{"devices", active}}}};
        ui::ManagerSnapshot snapshot;
        snapshot.devices = {{"I:mic", {}, {}, true}, {"O:two", {}, {}, false}, {"O:one", {}, {}, true}};
        {
            auto custom = output;
            custom["cycle"] = QJsonArray{"A", QJsonValue::Null, "missing", QJsonValue::Null, "B"};
            custom["presetOrder"] = QJsonArray{"B", QJsonValue::Null, "A"};
            require(ui::presetDisplayOrder(custom, library).first() == "B");
            auto configured = devices;
            configured["O:one"] = custom;
            auto copy = document;
            copy["devices"] = configured;
            const auto bypass = ui::planCycle(copy, snapshot);
            require(!bypass.enabled && bypass.index == 1 && bypass.count == 3);
            const auto resume = ui::planCycle(bypass.document, snapshot);
            require(resume.enabled && resume.index == 2 && resume.name == "B");
            require(ui::planCycle(resume.document, snapshot).name == "A");
            ui::renameCycleEntry(custom, "A", {});
            ui::renameCycleEntry(custom, "B", QStringLiteral("EQ 꺼짐"));
            auto collision = library;
            collision[QStringLiteral("EQ 꺼짐")] = library["B"];
            const auto display = ui::presetDisplayOrder(custom, collision);
            require(display.size() == 4 && display.first() == QStringLiteral("EQ 꺼짐") && display.at(1).isEmpty());
            const auto steps = ui::cycleSteps(custom, collision);
            require(steps.size() == 2 && steps.first().isEmpty() && steps.last() == QStringLiteral("EQ 꺼짐"));
        }
        const auto first = ui::planCycle(document, snapshot);
        require(first.error.isEmpty() && first.index == 1 && first.count == 3 && first.enabled && first.name == "B");
        const auto changed = first.document.value("devices").toObject();
        require(changed.value("O:two") == other && changed.value("I:mic") == other);
        require(changed.value("O:one").toObject().value("apps") == output.value("apps"));
        require(changed.value("O:one").toObject().value("nodes") == b);
        const auto off = ui::planCycle(first.document, snapshot);
        require(off.error.isEmpty() && !off.enabled && off.index == 2 && off.count == 3);
        require(off.document.value("devices") == first.document.value("devices"));
        auto remaining = active;
        remaining.remove("O:one");
        require(off.document.value("liveConfig").toObject().value("devices") == remaining);
        const auto restart = ui::planCycle(off.document, snapshot);
        require(restart.enabled && restart.index == 0 && restart.name == "A");
        require(restart.document.value("liveConfig").toObject().value("devices") == active);
        snapshot.devices[1].isDefault = true;
        require(!ui::planCycle(document, snapshot).error.isEmpty());
        snapshot.devices[2].isDefault = false;
        const auto single = ui::planCycle(document, snapshot);
        require(single.count == 2 && !single.enabled && single.index == 1);
        require(ui::planCycle(single.document, snapshot).name == "B");
        snapshot.devices[1].isDefault = false;
        require(!ui::planCycle(document, snapshot).error.isEmpty());
        snapshot.devices[2].isDefault = true;
        ui::renameCycleEntry(output, "B", "C");
        require(output.value("cycle").toArray().last().toString() == "C");
        ui::renameCycleEntry(output, "A", {});
        require(ui::cycleSteps(output, library).size() == 1);
        document["devices"] = QJsonObject{{"O:one", output}};
        require(!ui::planCycle(document, snapshot).error.isEmpty());
        output["cycle"] = QJsonArray{"B"};
        output["nodes"] = QJsonArray{};
        document["devices"] = QJsonObject{{"O:one", output}};
        require(!ui::planCycle(document, snapshot).error.isEmpty());
        document.remove("liveConfig");
        require(!ui::planCycle(document, snapshot).error.isEmpty());
        document["devices"] = devices;
        const auto initial = ui::planCycle(document, snapshot);
        require(initial.enabled && initial.name == "A" && initial.index == 0);
    }
    const auto all = ui::builtinPresets();
    const auto guid = QStringLiteral("{00000000-0000-0000-0000-000000000001}");
    const auto findPreset = [&](const char* filename) {
        QFile raw(QStringLiteral(":/defaults/defaults/") + filename + ".txt");
        require(raw.open(QIODevice::ReadOnly));
        const auto bytes = raw.readAll();
        for (const auto& value : all)
            if (QByteArray::fromBase64(value.toObject().value("sourceBytes").toString().toLatin1()) == bytes)
                return value.toObject();
        std::abort();
    };
    require(all.size() == 5);
    int index = 0;
    for (const auto name : {"test", "speaker", "earphone", "space_enhance"})
    {
        const auto preset = findPreset(name);
        const auto txt = ui::exportPresetText(preset, "preset.txt");
        require(txt.error.isEmpty() && !txt.bytes.contains("managed blocks"));
        const auto roundTrip = ui::prepareConfig({}, {}, guid, ui::importNodes(txt.bytes), true);
        const auto result = ui::prepareConfig({}, {}, guid, preset.value("nodes").toArray(), true);
        require(result.error.isEmpty() && result.bytes == roundTrip.bytes);
        require(preset.value("sourceEnabled").toBool() == (index == 0));
        if (index == 0) require(result.bytes.contains("Preamp: -5 dB") && result.bytes.count("Filter: ON") == 10);
        if (index == 1) require(result.bytes.contains("Preamp: -2.5 dB") && result.bytes.count("Filter: ON") == 8);
        if (index == 2) require(result.bytes.contains("Preamp: -2 dB") && result.bytes.count("Filter: ON") == 6);
        if (index == 3) require(result.bytes.contains("Copy: L=0.95*L+0.05*R\nCopy: R=0.95*R+0.05*L\n") &&
            result.bytes.contains("Channel: L\nFilter: ON") && result.bytes.contains("Channel: R\nFilter: ON"));
        ++index;
    }
    const auto mic = findPreset("mic");
    require(mic.value("sourceEnabled").toBool());
    const QStringList expected{"LoudMax64.dll", "rnnoise/vst/rnnoise_mono.dll", "ATKExpander x64.dll",
        "ReverbSolo.dll", "GSnap.dll", "LoudMax64.dll"};
    int plugin = 0;
    QString firstLoudMax;
    for (const auto& value : mic.value("nodes").toArray())
    {
        const auto node = value.toObject();
        if (node.value("kind").toInt() != 8)
        {
            require(node.value("kind").toInt() == 10);
            continue;
        }
        const auto state = node.value("pluginState").toString();
        require(plugin < expected.size() && node.value("pluginFile").toString() == expected.at(plugin));
        require(node.value("enabled").toBool() == (plugin != 3 && plugin != 4));
        require(ui::validPluginState(state));
        if (plugin == 0) firstLoudMax = state;
        if (plugin == 5) require(state != firstLoudMax);
        if (plugin == 1 || plugin == 3) require(state.startsWith("ChunkData "));
        ++plugin;
    }
    require(plugin == 6 && !ui::validPluginState("Library another.dll") && !ui::validPluginState("Gain 1\nInclude: x"));
    // Use an invalid relative path regardless of which trusted plug-ins are installed.
    auto invalidNodes = mic.value("nodes").toArray();
    for (qsizetype i = 0; i < invalidNodes.size(); ++i)
    {
        auto node = invalidNodes.at(i).toObject();
        if (node.value("kind").toInt() != 8 || !node.value("enabled").toBool()) continue;
        node["pluginFile"] = "../untrusted.dll";
        invalidNodes.replace(i, node);
        break;
    }
    require(!ui::prepareConfig({}, {}, guid, invalidNodes, true).error.isEmpty());
    const auto micTxt = ui::exportPresetText(mic, "mic-export.txt");
    require(micTxt.error.isEmpty() && micTxt.bytes.count("VSTPlugin:") == 6 &&
        micTxt.bytes.count("# VSTPlugin:") == 2 && micTxt.bytes.count("ChunkData") == 2);
    QTemporaryDir files;
    require(files.isValid());
    const auto speaker = findPreset("speaker");
    const auto saved = ui::savePresetText(files.path(), "speaker", speaker, false);
    require(saved.error.isEmpty());
    const auto savedPath = saved.preset.value("savePath").toString();
    require(!savedPath.isEmpty());
    const auto importedTxt = ui::readImportedPreset(savedPath);
    require(!importedTxt.value("nodes").toArray().isEmpty());
    {
        QFile changed(savedPath);
        require(changed.open(QIODevice::Append) && changed.write("# external edit\n") > 0);
    }
    require(!ui::savePresetText(files.path(), "speaker", saved.preset, false).error.isEmpty());
    const auto copied = ui::savePresetText(files.path(), "speaker", saved.preset, true);
    require(copied.error.isEmpty() && copied.preset.value("savePath").toString() != savedPath);

    const auto legacyPath = files.filePath("speaker.json");
    require(ui::writeJson(legacyPath, QJsonObject{{"version", 1}, {"preset", speaker}}));
    require(ui::readImportedPreset(legacyPath).value("nodes") == speaker.value("nodes"));
    for (const auto name : {"root.txt", "child.txt"})
    {
        QFile file(files.filePath(name));
        require(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(name).startsWith("root") ? "Device: all\nInclude: child.txt\n" :
            "Stage: capture\nPreamp: -3 dB\nInclude: root.txt\n");
    }
    const auto imported = ui::importFile(files.filePath("root.txt"));
    require(imported.size() == 3);
    const auto child = imported.last().toObject().value("includeNodes").toArray();
    require(child.size() == 3 && child.first().toObject().value("text") == "Stage: capture");
    const auto exported = ui::exportPresetText(QJsonObject{{"nodes", QJsonArray{imported.at(1), imported.at(2)}}},
        files.filePath("export/test.txt"));
    require(exported.error.isEmpty() && exported.bytes.contains("Device: all"));
    require(exported.bytes.contains(QDir::toNativeSeparators("../child.txt").toUtf8()));
    require(!ui::prepareConfig({}, {}, guid, imported, true).error.isEmpty());
}
