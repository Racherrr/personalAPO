#include "MigrationTransaction.h"
#include "Core/Config/ApoConfig.h"
#include "../Manager/TargetFormat.h"
#include "../Manager/EndpointMigration.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStringDecoder>
#include <array>
#ifdef Q_OS_WIN
#include "../Manager/DevLifecycleLock.h"

#endif

using namespace Qt::StringLiterals;

namespace ui
{
namespace
{
constexpr qint64 JsonLimit = 16 * 1024 * 1024;
constexpr qint64 TextLimit = 1024 * 1024;
constexpr qint64 JournalLimit = manager::MigrationJournalLimit;
constexpr std::array<qint64, 3> Limits{TextLimit, JsonLimit, TextLimit};

struct Image
{
    bool present{};
    QByteArray bytes;
    QByteArray hash() const { return configHash((present ? QByteArray("1") : QByteArray("0")) + bytes); }
};
using Images = std::array<Image, 3>;

QString journalPath(const QString& directory)
{
    return directory + QChar(u'/') + manager::MigrationJournalName;
}
QStringList paths(const QString& directory, const QString& config)
{
    return {config, directory + "/ui-drafts.json", directory + "/device-aliases.txt"};
}
std::optional<Image> readImage(const QString& path, qint64 limit)
{
    const QFileInfo info(path);
    if (path.isEmpty() || info.isSymLink() || info.isJunction()) return std::nullopt;
    if (!info.exists()) return Image{};
    if (!info.isFile()) return std::nullopt;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > limit) return std::nullopt;
    auto data = file.read(limit + 1);
    if (file.error() != QFile::NoError || data.size() > limit) return std::nullopt;
    return Image{true, std::move(data)};
}

bool replaceImage(const QString& path, const QByteArray& expected, const Image& after, qint64 limit)
{
    const auto current = readImage(path, limit);
    if (!current || current->hash() != expected || after.bytes.size() > limit) return false;
    if (expected == after.hash()) return true;
    if (!after.present) return QFile::remove(path);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(after.bytes) != after.bytes.size()) return false;
    const auto checked = readImage(path, limit);
    return checked && checked->hash() == expected && file.commit();
}

QJsonObject encodeTicket(const EndpointMigration& ticket)
{
    return {{"token", ticket.token}, {"logicalId", ticket.logicalId}, {"oldKey", ticket.oldKey},
        {"oldGuid", ticket.oldGuid}, {"newKey", ticket.newKey}, {"newGuid", ticket.newGuid}};
}

std::optional<bool> mappingCommitted(const QString& directory, const EndpointMigration& ticket)
{
    const auto file = readImage(directory + "/Manager/targets.txt", manager::targetFormat::MaxChars * 2);
    if (!file || !file->present) return std::nullopt;
    QStringDecoder decode(QStringDecoder::Utf16LE);
    const auto contents = QString(decode(file->bytes));
    std::vector<manager::Target> targets;
    bool enabled{}, current{};
    if (decode.hasError() || !manager::targetFormat::decode(contents.toStdWString(), targets, enabled, current) || !current)
        return std::nullopt;
    for (const auto& target : targets)
    {
        if (target.logicalId != ticket.logicalId.toStdWString()) continue;
        const auto key = (target.direction == manager::Direction::input ? u"I:"_s : u"O:"_s) +
            QString::fromStdWString(target.id);
        const auto guid = QString::fromStdWString(target.identity.guid);
        if (key == ticket.newKey && guid.compare(ticket.newGuid, Qt::CaseInsensitive) == 0) return true;
        if (key == ticket.oldKey && guid.compare(ticket.oldGuid, Qt::CaseInsensitive) == 0) return false;
    }
    return std::nullopt;
}

MigrationResult pending()
{
    return {MigrationOutcome::pending, u"장치 이전 결과를 확정할 수 없습니다. 설정 편집을 중단했습니다. Manager와 편집기를 다시 열어 이전 결과를 확인하세요."_s};
}

MigrationResult reconcile(const QString& directory, quintptr editor)
{
    const auto journal = readImage(journalPath(directory), JournalLimit);
    if (!journal || !journal->present) return pending();
    const std::string_view bytes(journal->bytes.constData(), journal->bytes.size());
    const bool currentFormat = bytes.substr(0, manager::MigrationJournalPrefix.size()) == manager::MigrationJournalPrefix;
    const auto start = currentFormat ? static_cast<qsizetype>(manager::MigrationJournalPrefix.size() + 39) : 0;
    const auto data = QJsonDocument::fromJson(journal->bytes.mid(start)).object();
    const auto fields = data.value("endpoint").toObject();
    const EndpointMigration ticket{fields.value("token").toString(), fields.value("logicalId").toString(),
        fields.value("oldKey").toString(), fields.value("oldGuid").toString(), fields.value("newKey").toString(),
        fields.value("newGuid").toString(), {}};
    const auto config = installedConfigPath();
    const auto files = data.value("files").toArray();
    if (data.value("version").toInt() != (currentFormat ? 2 : 1) || !validMigration(ticket) ||
        (currentFormat && !manager::migrationJournalMatches(bytes, ticket.token.toStdString())) || config.isEmpty() ||
        data.value("config").toString() != config || files.size() != static_cast<qsizetype>(Limits.size())) return pending();
    // Cancel a queued in-memory approval before interpreting targets.txt, also after
    // an IPC timeout or process restart. Never roll back while commit may still run.
    if (requestMigration(u'X', ticket.token, editor) != manager::MigrationCancelled) return pending();
    const auto committed = mappingCommitted(directory, ticket);
    if (!committed) return pending();

    const auto names = paths(directory, config);
    Images before;
    std::array<QByteArray, 3> currentHashes;
    for (size_t i = 0; i < before.size(); ++i)
    {
        const auto entry = files.at(i).toObject();
        const auto original = QByteArray::fromBase64Encoding(entry.value("before").toString().toLatin1(),
            QByteArray::AbortOnBase64DecodingErrors);
        if (!original || original.decoded.size() > Limits[i] || !entry.value("present").isBool()) return pending();
        before[i] = {entry.value("present").toBool(), original.decoded};
        if ((!before[i].present && (i < 2 || !before[i].bytes.isEmpty())) ||
            before[i].hash() != entry.value("beforeHash").toString().toLatin1()) return pending();
        const auto after = entry.value("afterHash").toString().toLatin1();
        const auto current = readImage(names.at(i), Limits[i]);
        if (!current || after.size() != 64 || QByteArray::fromHex(after).toHex() != after) return pending();
        currentHashes[i] = current->hash();
        const auto state = migrationFileState(currentHashes[i], before[i].hash(), after);
        if (state == MigrationFileState::conflict || (*committed && state != MigrationFileState::switched))
            return pending();
    }
    if (!*committed)
        for (size_t i = before.size(); i-- > 0;)
            if (!replaceImage(names.at(i), currentHashes[i], before[i], Limits[i])) return pending();
    if (!QFile::remove(journalPath(directory))) return pending();
    return *committed ? MigrationResult{MigrationOutcome::committed, u"장치 이전 완료 · APO 등록 확인, 실제 음향은 미검증입니다."_s} :
        MigrationResult{MigrationOutcome::refused, u"장치 이전을 적용하지 못했습니다. 이전 설정을 보존했습니다."_s};
}
}

MigrationPreview previewMigration(const QString& directory, const EndpointMigration& ticket, const QJsonObject& current)
{
    const auto configPath = installedConfigPath();
    const auto config = readImage(configPath, TextLimit);
    const auto document = readImage(directory + "/ui-drafts.json", JsonLimit);
    const auto aliases = readImage(directory + "/device-aliases.txt", TextLimit);
    if (!config || !config->present || !aliases || !document || !document->present ||
        QJsonDocument::fromJson(document->bytes).object() != current)
        return {u"설정 파일이 변경되었거나 읽을 수 없습니다. 이전 장치의 설정을 유지했습니다."_s, {}};
    return {prepareMigration(ticket, current, aliases->bytes, configPath, config->bytes).error,
        {config->hash(), document->hash(), aliases->hash()}};
}

bool hasMigrationJournal(const QString& directory)
{
    const QFileInfo info(journalPath(directory));
    return info.exists() || info.isSymLink() || info.isJunction();
}

MigrationResult reconcileMigration(const QString& directory, quintptr editor)
{
#ifdef Q_OS_WIN
    manager::DevLifecycleLock lock;
    if (!lock) return pending();
#endif
    return reconcile(directory, editor);
}

MigrationResult runMigration(const QString& directory, const EndpointMigration& ticket,
    const QJsonObject& current, const MigrationPreview& preview, quintptr editor)
{
    const auto refused = [](const QString& error) { return MigrationResult{MigrationOutcome::refused, error}; };
#ifdef Q_OS_WIN
    manager::DevLifecycleLock lock;
    if (!lock) return refused(u"다른 등록 또는 복구 작업이 진행 중입니다."_s);
#endif
    if (hasMigrationJournal(directory)) return pending();
    if (requestMigration(u'P', ticket.token, editor) != manager::MigrationReady ||
        mappingCommitted(directory, ticket) != std::optional<bool>{false})
        return refused(u"승인된 장치 또는 등록 상태가 변경되었습니다."_s);

    const auto config = installedConfigPath();
    const auto names = paths(directory, config);
    Images before;
    for (size_t i = 0; i < before.size(); ++i)
    {
        const auto image = readImage(names.at(i), Limits[i]);
        if (!image || image->hash() != preview.hashes[i])
            return refused(u"미리보기 이후 설정 파일이 변경되었습니다. 이전 설정을 확인하세요."_s);
        before[i] = *image;
    }
    if (!before[0].present || !before[1].present || QJsonDocument::fromJson(before[1].bytes).object() != current)
        return refused(u"편집기 설정이 외부에서 변경되었습니다. 다시 열어 확인하세요."_s);
    const auto prepared = prepareMigration(ticket, current, before[2].bytes, config, before[0].bytes);
    if (!prepared.error.isEmpty()) return refused(prepared.error);
    const Images after{{{true, prepared.config},
        {true, prepared.document == current ? before[1].bytes : QJsonDocument(prepared.document).toJson()},
        {before[2].present, prepared.aliases}}};
    const auto hashText = [](const Image& image) { return QString::fromLatin1(image.hash()); };
    QJsonArray journal;
    for (size_t i = 0; i < before.size(); ++i)
    {
        if (after[i].bytes.size() > Limits[i]) return refused(u"장치 이전 후의 설정이 파일 크기 한도를 초과합니다."_s);
        journal.append(QJsonObject{{"present", before[i].present}, {"before", QString::fromLatin1(before[i].bytes.toBase64())},
            {"beforeHash", hashText(before[i])}, {"afterHash", hashText(after[i])}});
    }
    const Image evidence{true, QByteArray::fromStdString(manager::migrationJournalHeader(ticket.token.toStdString())) +
        QJsonDocument(QJsonObject{{"version", 2}, {"endpoint", encodeTicket(ticket)},
        {"config", config}, {"files", journal}}).toJson(QJsonDocument::Compact)};
    if (!replaceImage(journalPath(directory), Image{}.hash(), evidence, JournalLimit))
        return refused(u"이전 상태를 보관할 수 없습니다. 설정은 유지했습니다."_s);
    if (before[0].bytes != after[0].bytes &&
        !replaceConfig(config, directory + "/config-backups", before[0].bytes, after[0].bytes).isEmpty())
        return reconcile(directory, editor);
    for (size_t i = 1; i < before.size(); ++i)
        if (!replaceImage(names.at(i), before[i].hash(), after[i], Limits[i])) return reconcile(directory, editor);
    for (size_t i = 0; i < before.size(); ++i)
    {
        const auto checked = readImage(names.at(i), Limits[i]);
        if (!checked || checked->hash() != after[i].hash()) return reconcile(directory, editor);
    }
    const auto result = requestMigration(u'C', ticket.token, editor);
    return result ? reconcile(directory, editor) : pending();
}
}
