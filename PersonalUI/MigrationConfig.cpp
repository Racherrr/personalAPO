#include "MigrationConfig.h"
#include "Core/Config/ApoConfig.h"
#include "../Manager/TargetFormat.h"
#include <QJsonArray>
#include <QStringConverter>

using namespace Qt::StringLiterals;

namespace ui
{
MigrationFileState migrationFileState(const QByteArray& actual, const QByteArray& before, const QByteArray& after)
{
    if (actual == after) return MigrationFileState::switched;
    if (actual == before) return MigrationFileState::original;
    return MigrationFileState::conflict;
}

bool validMigration(const EndpointMigration& ticket)
{
    using namespace manager::targetFormat;
    const auto validKey = [](const QString& key) {
        return (key.startsWith("I:") || key.startsWith("O:")) && validId(key.mid(2).toStdWString());
    };
    return validGuid(ticket.token.toStdWString()) && validGuid(ticket.logicalId.toStdWString()) &&
        validGuid(ticket.oldGuid.toStdWString()) && validGuid(ticket.newGuid.toStdWString()) &&
        validKey(ticket.oldKey) && validKey(ticket.newKey) && ticket.oldKey[0] == ticket.newKey[0] &&
        (ticket.oldKey != ticket.newKey || ticket.oldGuid.compare(ticket.newGuid, Qt::CaseInsensitive) != 0);
}

MigrationConfig prepareMigration(const EndpointMigration& ticket, const QJsonObject& document,
    const QByteArray& aliasBytes, const QString& configPath, const QByteArray& original)
{
    const auto invalid = [](const QString& message) { return MigrationConfig{message, {}, {}, {}}; };
    if (!validMigration(ticket) || document.value("version").toInt() != 1 || configPath.isEmpty())
        return invalid(u"장치 이전 정보 또는 설정 형식을 확인할 수 없습니다."_s);
    const auto oldGuid = ticket.oldGuid.toLower();
    const auto newGuid = ticket.newGuid.toLower();
    const bool rekey = ticket.oldKey != ticket.newKey;
    const bool rename = oldGuid != newGuid;
    const auto conflict = u"교체 장치에 설정이 이미 있거나 기존 설정과 안전하게 연결할 수 없습니다."_s;

    if ((document.contains("devices") && !document.value("devices").isObject()) ||
        (document.contains("liveConfig") && !document.value("liveConfig").isObject()))
        return invalid(conflict);
    auto next = document;
    auto devices = document.value("devices").toObject();
    auto live = document.value("liveConfig").toObject();
    if (live.contains("devices") && !live.value("devices").isObject()) return invalid(conflict);
    auto applied = live.value("devices").toObject();
    if ((rekey && (devices.contains(ticket.newKey) || applied.contains(ticket.newKey))) ||
        (devices.contains(ticket.oldKey) && !devices.value(ticket.oldKey).isObject()))
        return invalid(conflict);

    QStringDecoder decode(QStringDecoder::Utf16LE);
    const auto aliasText = QString(decode(aliasBytes));
    if (decode.hasError() || aliasText.contains(QChar::Null) || (aliasBytes.size() % 2)) return invalid(conflict);
    auto lines = aliasText.split(u'\n');
    bool oldAlias = false;
    for (auto& line : lines)
    {
        const auto split = line.indexOf(u'\t');
        if (split < 0) continue;
        const auto key = line.left(split);
        if (rekey && key == ticket.newKey) return invalid(conflict);
        if (key != ticket.oldKey) continue;
        if (oldAlias || split + 1 == line.size()) return invalid(conflict);
        oldAlias = true;
        if (rekey) line.replace(0, split, ticket.newKey);
    }
    QByteArray aliases = rekey && oldAlias ? QStringEncoder(QStringEncoder::Utf16LE)(lines.join(u'\n')) : aliasBytes;
    if (rekey && oldAlias && aliasBytes.startsWith(QByteArray("\xff\xfe", 2))) aliases.prepend(QByteArray("\xff\xfe", 2));

    const auto parsed = inspectManagedConfig(original);
    if (!parsed.error.isEmpty()) return invalid(parsed.error);
    if (live.contains("unmappedGuids") && !live.value("unmappedGuids").isArray()) return invalid(conflict);
    for (const auto& item : live.value("unmappedGuids").toArray())
        if (item.toString().compare(oldGuid, Qt::CaseInsensitive) == 0 ||
            item.toString().compare(newGuid, Qt::CaseInsensitive) == 0) return invalid(conflict);
    const bool powered = applied.contains(ticket.oldKey);
    if ((!live.isEmpty() && (live.value("path").toString() != configPath ||
            live.value("hash").toString().toLatin1() != configHash(original))) ||
        (rename && parsed.blocks.contains(newGuid)) || parsed.blocks.contains(oldGuid) != powered)
        return invalid(u"현재 APO 설정의 소유 범위 또는 체크섬을 확인할 수 없습니다."_s);
    if (!powered && devices.value(ticket.oldKey).toObject().value("bundlePending").toBool())
        return invalid(u"초기 프리셋 적용 여부를 먼저 확인하세요. 이전 과정에서는 EQ 전원을 바꾸지 않습니다."_s);
    if (powered && (!parsed.managed || !devices.value(ticket.oldKey).toObject().value("nodes").isArray()))
        return invalid(conflict);

    auto config = original;
    if (powered && rename)
    {
        const auto block = parsed.blocks.value(oldGuid);
        const auto headerEnd = original.indexOf('\n', block.start);
        const auto deviceEnd = original.indexOf('\n', headerEnd + 1);
        const auto endOfLine = original[block.end - 1] == '\n' ? block.end - 1 : block.end;
        const auto footerStart = original.lastIndexOf('\n', endOfLine - 1) + 1;
        if (headerEnd < block.start || deviceEnd <= headerEnd || footerStart <= deviceEnd) return invalid(conflict);
        // Remap only the three manager-owned structural GUIDs. Preserve the exact DSP text and any other blocks.
        const auto remap = [&](qsizetype start, qsizetype length, qsizetype prefix) {
            auto line = config.mid(start, length);
            line.replace(prefix, oldGuid.size(), newGuid.toLatin1());
            config.replace(start, length, line);
        };
        remap(footerStart, block.end - footerStart, QByteArray("# end personalAPO ").size());
        remap(headerEnd + 1, deviceEnd - headerEnd, QByteArray("Device: ").size());
        remap(block.start, headerEnd - block.start, QByteArray("# begin personalAPO ").size());
        const auto verified = inspectManagedConfig(config);
        if (!verified.error.isEmpty() || verified.blocks.contains(oldGuid) || !verified.blocks.contains(newGuid) ||
            verified.blocks.value(newGuid).commands != block.commands) return invalid(conflict);
    }
    if (rekey && devices.contains(ticket.oldKey))
    {
        devices.insert(ticket.newKey, devices.take(ticket.oldKey));
        next["devices"] = devices;
    }
    if (!live.isEmpty())
    {
        if (rekey && powered) applied.insert(ticket.newKey, applied.take(ticket.oldKey));
        if (live.contains("devices") || powered) live["devices"] = applied;
        if (config != original) live["hash"] = QString::fromLatin1(configHash(config));
        next["liveConfig"] = live;
    }
    return {{}, next, aliases, config};
}
}
