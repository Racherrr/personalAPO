#include "PresetStore.h"
#include "SettingsStore.h"
#include "ApoConfig.h"
#include "ConfigImport.h"
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QUuid>

using namespace Qt::StringLiterals;

namespace ui
{
QJsonObject readImportedPreset(const QString& path)
{
    if (QFileInfo(path).suffix().compare("txt", Qt::CaseInsensitive) == 0)
    {
        auto nodes = ui::importFile(path);
        if (nodes.isEmpty()) return {};
        const auto source = nodes.takeAt(0).toObject();
        return {{"nodes", nodes}, {"sourceBytes", source.value("sourceBytes")},
            {"sourcePath", source.value("sourcePath")}};
    }
    const auto incoming = readJson(path).object();
    if (incoming.value("version").toInt() != 1) return {};
    auto preset = incoming.value("preset").toObject();
    if (!preset.value("nodes").isArray()) return {};
    preset.remove("savePath");
    preset.remove("saveHash");
    auto nodes = preset.value("nodes").toArray();
    for (qsizetype i = nodes.size(); i > 0;)
    {
        const auto node = nodes.at(--i).toObject();
        if (node.contains("sourceBytes") && node.contains("sourcePath") && node.value("kind").toInt() == 11)
        {
            preset["sourceBytes"] = node.value("sourceBytes");
            preset["sourcePath"] = node.value("sourcePath");
            nodes.removeAt(i);
        }
    }
    preset["nodes"] = nodes;
    QJsonObject imported{{"presets", QJsonObject{{"imported", preset}}}};
    ui::migrateLegacyVst(imported);
    return imported.value("presets").toObject().value("imported").toObject();
}

PresetWrite savePresetText(const QString& folder, const QString& name, QJsonObject preset, bool saveAs)
{
    auto path = saveAs ? QString{} : preset.value("savePath").toString();
    if (path.isEmpty())
    {
        if (!QDir().mkpath(folder))
        {
            return {{}, u"프리셋 폴더를 만들 수 없습니다."_s};
        }
        path = folder + '/' + QString::fromLatin1(ui::configHash(name.toUtf8())) + ".txt";
        if (QFileInfo::exists(path))
            path = folder + '/' + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".txt";
    }
    else
    {
        const auto previous = ui::readConfig(path);
        if (!previous.error.isEmpty() || ui::configHash(previous.bytes) != preset.value("saveHash").toString().toLatin1())
        {
            return {{}, u"원본 파일이 변경되었습니다. 다른 이름으로 저장하세요."_s};
        }
    }
    const QFileInfo dest(path);
    const QFileInfo live(ui::installedConfigPath());
    if (!live.filePath().isEmpty() && (dest.absoluteFilePath().compare(live.absoluteFilePath(), Qt::CaseInsensitive) == 0 ||
        (!dest.canonicalFilePath().isEmpty() && dest.canonicalFilePath().compare(live.canonicalFilePath(), Qt::CaseInsensitive) == 0)))
    {
        return {{}, u"현재 적용 중인 config.txt와 다른 경로를 선택하세요."_s};
    }
    const auto result = ui::exportPresetText(preset, path);
    QSaveFile file(path);
    if (!result.error.isEmpty() || !file.open(QIODevice::WriteOnly) ||
        file.write(result.bytes) != result.bytes.size() || !file.commit())
    {
        return {{}, result.error.isEmpty() ? u"프리셋을 저장하지 못했습니다."_s : result.error};
    }
    preset["savePath"] = path;
    preset["saveHash"] = QString::fromLatin1(ui::configHash(result.bytes));
    return {preset, {}};
}
}
