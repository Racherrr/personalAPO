#include "../Core/Config/ApoConfig.h"
#include "../Core/Config/ConfigImport.h"
#include "../Core/Config/TrustedVst.h"
#include "../Core/Presets/PresetStore.h"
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
