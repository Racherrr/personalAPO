#include "../Core/Config/ApoConfig.h"

#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QTemporaryDir>
#include <cstdlib>

namespace
{
void require(bool condition)
{
    if (!condition) std::abort();
}
}

int main()
{
    const QString a = "{00000000-0000-0000-0000-000000000001}";
    const QString b = "{00000000-0000-0000-0000-000000000002}";
    const QByteArray original = "# original comments\r\n";
    const QJsonArray enabled{
        QJsonObject{{"kind", 0}, {"gain", -4.5}}, QJsonObject{{"kind", 10}, {"text", "Device: all"}},
        QJsonObject{{"kind", 4}, {"channels", QJsonArray{"L", "R", "LFE"}}},
        QJsonObject{{"kind", 5}, {"matrix", QJsonObject{{"L", QJsonObject{{"L", 0.5}, {"R", -0.25}}}}}},
        QJsonObject{{"kind", 6}, {"delayMs", 10}},
        QJsonObject{{"kind", 11}, {"text", "Include: foreign.txt"}, {"enabled", false}},
        QJsonObject{{"kind", 1}, {"filters", QJsonArray{QJsonObject{{"type", 5}, {"hz", 1000}, {"q", 1}, {"gain", 3}}}}}
    };
    const auto first = ui::prepareConfig(original, {}, a, enabled, true);
    require(first.error.isEmpty() && first.bytes.startsWith(original) && first.bytes.contains("Preamp: -4.500000 dB"));
    require(first.bytes.contains("Channel: L R LFE"));
    require(first.bytes.contains("Copy: L=0.500000*L+-0.250000*R"));
    require(!first.bytes.contains("Device: all") && !first.bytes.contains("Include: foreign.txt"));
    require(first.bytes.indexOf("Preamp:") < first.bytes.indexOf("Delay:") &&
        first.bytes.indexOf("Delay:") < first.bytes.indexOf("Filter:"));
    const QString endpoint = "{C6973F18-FA20-40A3-992A-CE955F33B0A2}";
    const auto attenuation = ui::prepareConfig(original, {}, endpoint,
        {QJsonObject{{"kind", 0}, {"editorParameters", "-20 dB"}}}, true);
    require(attenuation.error.isEmpty() && attenuation.bytes.contains(
        "Device: {c6973f18-fa20-40a3-992a-ce955f33b0a2}\nPreamp: -20 dB\n"));
    require(!ui::prepareConfig(original, {}, endpoint + '\n', enabled, true).error.isEmpty());
    require(!ui::prepareConfig(original, {}, "{0.0.0.00000000}." + endpoint, enabled, true).error.isEmpty());
    QTemporaryDir impulseDirectory;
    QFile impulse(impulseDirectory.filePath("speaker response.wav"));
    require(impulse.open(QIODevice::WriteOnly));
    impulse.close();
    const auto convolution = ui::prepareConfig(original, {}, a,
        {QJsonObject{{"kind", 7}, {"referencePath", impulse.fileName()}}}, true);
    require(convolution.error.isEmpty() && convolution.bytes.contains("Convolution: ") &&
        convolution.bytes.contains("speaker response.wav"));
    require(!ui::prepareConfig(original, {}, a,
        {QJsonObject{{"kind", 7}, {"referencePath", impulse.fileName() + "\nInclude: extra.txt"}}}, true).error.isEmpty());
    require(!ui::prepareConfig(original, {}, a,
        {QJsonObject{{"kind", 8}, {"text", "VSTPlugin: Library test.dll"}}}, true).error.isEmpty());
    const auto second = ui::prepareConfig(first.bytes, ui::configHash(first.bytes), b, enabled, true);
    require(second.error.isEmpty() && second.bytes.startsWith(first.bytes));
    const auto restarted = ui::prepareConfig(second.bytes, {}, a,
        {QJsonObject{{"kind", 0}, {"editorParameters", "-20 dB"}}}, true);
    const auto oldBlocks = ui::inspectManagedConfig(second.bytes);
    const auto newBlocks = ui::inspectManagedConfig(restarted.bytes);
    require(restarted.error.isEmpty() && newBlocks.blocks.size() == 2);
    require(newBlocks.blocks.value(a).commands == "Preamp: -20 dB\n");
    require(newBlocks.blocks.value(b).commands == oldBlocks.blocks.value(b).commands);
    const auto disabledAfterRestart = ui::prepareConfig(restarted.bytes, {}, a, {}, false);
    require(ui::inspectManagedConfig(disabledAfterRestart.bytes).blocks.keys() == QStringList{b});
    require(!ui::prepareConfig(second.bytes + "Preamp: 3 dB\n", {}, a, enabled, true).error.isEmpty());
    require(!ui::inspectManagedConfig(second.bytes + second.bytes.mid(second.bytes.indexOf("# begin"))).error.isEmpty());
    require(!ui::inspectManagedConfig(QByteArray(second.bytes).replace("Preamp:", "Device:")).error.isEmpty());
    const auto windowsLines = QByteArray(second.bytes).replace("\r\n", "\n").replace("\n", "\r\n");
    require(ui::inspectManagedConfig(windowsLines).blocks.size() == 2);
    const auto disabled = ui::prepareConfig(second.bytes, ui::configHash(second.bytes), a, {}, false);
    require(disabled.error.isEmpty() && !disabled.bytes.contains(a.toLatin1()) && disabled.bytes.contains(b.toLatin1()));
    require(!ui::prepareConfig(second.bytes + "# modified", ui::configHash(second.bytes), a, {}, true).error.isEmpty());
    require(!ui::prepareConfig("Include: chain.txt", {}, a, enabled, true).error.isEmpty());
    require(!ui::prepareConfig(original, {}, "all", enabled, true).error.isEmpty());
    require(!ui::prepareConfig(original, {}, a, {QJsonObject{{"kind", 11}, {"text", "Device: all"}}}, true).error.isEmpty());

    const auto native = ui::prepareConfig(original, {}, a, {
        QJsonObject{{"kind", 0}, {"editorParameters", "45.5 dB"}},
        QJsonObject{{"kind", 2}, {"editorParameters", "20 -2; 100 1.25"}},
        QJsonObject{{"kind", 6}, {"editorParameters", "7 samples"}},
        QJsonObject{{"kind", 3}, {"filters", QJsonArray{
            QJsonObject{{"editorParameters", "ON PK Fc 1000 Hz Gain 3 dB BW Oct 1.2"}}}}}
    }, true);
    require(native.error.isEmpty() && native.bytes.contains("Preamp: 45.5 dB"));
    require(native.bytes.contains("GraphicEQ: 20 -2; 100 1.25") && native.bytes.contains("Delay: 7 samples"));
    require(native.bytes.contains("Filter: ON PK Fc 1000 Hz Gain 3 dB BW Oct 1.2"));
    require(!ui::prepareConfig(original, {}, a, {QJsonObject{{"kind", 0},
        {"editorParameters", "4 dB\nDevice: all"}}}, true).error.isEmpty());
    require(!ui::prepareConfig(original, {}, a, {QJsonObject{{"kind", 2},
        {"editorParameters", "100 1; 100 2"}}}, true).error.isEmpty());

    QTemporaryDir temporary;
    require(temporary.isValid());
    const auto path = temporary.filePath("config.txt");
    const auto backups = temporary.filePath("backups");
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(original) == original.size());
    file.close();
    require(!ui::replaceConfig(path, backups, "wrong", first.bytes).isEmpty());
    require(ui::readConfig(path).bytes == original);
    require(ui::replaceConfig(path, backups, original, first.bytes).isEmpty());
    require(ui::readConfig(path).bytes == first.bytes);
    require(ui::readConfig(backups + '/' + QString::fromLatin1(ui::configHash(original)) + ".txt").bytes == original);
    require(ui::replaceConfig(path, backups, first.bytes, original).isEmpty());
    require(ui::readConfig(path).bytes == original);
    const auto originalHash = ui::configHash(original);
    auto previous = original;
    for (int i = 0; i < 9; ++i)
    {
        const auto next = QByteArray("# backup ") + QByteArray::number(i);
        require(ui::replaceConfig(path, backups, previous, next, true, originalHash).isEmpty());
        previous = next;
    }
    require(QDir(backups).entryList({"*.txt"}, QDir::Files).size() == 6);
    const auto burstHash = ui::configHash(previous);
    require(ui::replaceConfig(path, backups, previous, "# burst 1", true, originalHash).isEmpty());
    require(ui::replaceConfig(path, backups, "# burst 1", "# burst 2", false, originalHash).isEmpty());
    require(QFile::exists(backups + '/' + QString::fromLatin1(burstHash) + ".txt"));
    require(!QFile::exists(backups + '/' + QString::fromLatin1(ui::configHash("# burst 1")) + ".txt"));
    require(!ui::cleanConfigBackups(backups, {}).isEmpty());
    require(ui::cleanConfigBackups(backups, originalHash).isEmpty());
    require(ui::readConfig(backups + '/' + QString::fromLatin1(originalHash) + ".txt").bytes == original);
}
