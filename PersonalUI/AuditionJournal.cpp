#include "AuditionJournal.h"
#include "Core/Config/ApoConfig.h"
#include "ComparisonSession.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>
#include <cmath>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace ui
{
namespace
{
constexpr auto JournalLimit = 2 * 1024 * 1024;
const QString changed = u"APO 설정이 외부에서 변경되어 비교 작업을 중단했습니다. 복원 기록은 보존됩니다."_s;
const QString badRecord = u"EQ 비교 복원 기록을 확인할 수 없습니다. 원본과 현재 설정을 보존했습니다."_s;

bool plain(const QString& path)
{
    const QFileInfo info(path);
    return !info.isSymLink() && !info.isJunction() && (!info.exists() || info.isFile());
}

bool hashValid(const QByteArray& hash)
{
    return hash.size() == 64 && QByteArray::fromHex(hash).toHex() == hash;
}

bool uuidValid(const QString& guid)
{
    static const QRegularExpression pattern(R"(\A\{[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}\}\z)");
    return pattern.match(guid).hasMatch();
}

QString removeRecord(const QString& path)
{
    return !AuditionJournal::exists(path) || QFile::remove(path) ? QString{} :
        u"EQ 비교 복원 기록을 정리하지 못했습니다."_s;
}
}

bool AuditionJournal::exists(const QString& record)
{
#ifdef Q_OS_WIN
    if (GetFileAttributesW(reinterpret_cast<LPCWSTR>(record.utf16())) != INVALID_FILE_ATTRIBUTES) return true;
    const auto error = GetLastError();
    return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
#else
    const QFileInfo info(record);
    return info.exists() || info.isSymLink() || info.isJunction();
#endif
}

QString AuditionJournal::begin(const QString& record, ConfigWrite scope, bool powered)
{
    if (record.isEmpty() || scope.path.isEmpty() || !plain(scope.path) || exists(record) || !uuidValid(scope.guid) ||
        !(scope.id.startsWith("O:") || scope.id.startsWith("I:")))
        return u"비교를 시작할 장치 또는 이전 복원 기록을 확인하세요."_s;
    const auto file = readConfig(scope.path);
    if (!file.error.isEmpty()) return file.error;
    const auto hash = configHash(file.bytes);
    const auto managed = inspectManagedConfig(file.bytes);
    const auto guid = scope.guid.toLower();
    if (!managed.error.isEmpty()) return managed.error;
    if ((scope.expected.isEmpty() ? !managed.blocks.isEmpty() : scope.expected != hash) ||
        managed.blocks.contains(guid) != powered)
        return u"현재 설정 해시와 장치 EQ 상태가 저장된 정보와 일치하지 않습니다."_s;
    if (powered)
        if (const auto error = validateComparison(importNodes(managed.blocks.value(guid).commands)); !error.isEmpty())
            return error;
    scope_ = std::move(scope);
    record_ = record;
    session_ = QUuid::createUuid().toString();
    original_ = file.bytes;
    revision_ = hash;
    powered_ = powered;
    return {};
}

bool AuditionJournal::saveState(const QByteArray& pending, const QString& commit) const
{
    if (!plain(record_)) return false;
    const QJsonObject value{{"version", 1}, {"session", session_}, {"path", scope_.path},
        {"endpoint", scope_.id}, {"guid", scope_.guid}, {"powered", powered_},
        {"original", QString::fromLatin1(original_.toBase64())}, {"originalHash", QString::fromLatin1(configHash(original_))},
        {"current", QString::fromLatin1(revision_)}, {"pending", QString::fromLatin1(pending)}, {"commit", commit}};
    const auto bytes = QJsonDocument(value).toJson(QJsonDocument::Compact);
    QSaveFile file(record_);
    return bytes.size() <= JournalLimit && file.open(QIODevice::WriteOnly) &&
        file.write(bytes) == bytes.size() && file.commit();
}

WriteResult AuditionJournal::transition(const AuditionEdit& edit, const QString& commit)
{
    if (record_.isEmpty() || !staged_.isEmpty() || !plain(scope_.path)) return {badRecord, {}, {}};
    const auto current = readConfig(scope_.path);
    if (!current.error.isEmpty()) return {current.error, {}, {}};
    if (configHash(current.bytes) != revision_) return {changed, {}, {}};
    auto nodes = edit.nodes;
    if (edit.enabled && edit.gain != 0)
    {
        if (!std::isfinite(edit.gain) || std::abs(edit.gain) > 100)
            return {u"임시 비교 Gain이 적용 범위를 벗어났습니다."_s, {}, {}};
        nodes.prepend(QJsonObject{{"kind", 0}, {"editorParameters", QString::number(edit.gain, 'g', 17) + " dB"}});
    }
    // Always build from the committed bytes. Bypassing an initially disabled
    // endpoint therefore restores exactly those bytes, including file layout.
    const auto desired = edit.enabled ? prepareConfig(original_, {}, scope_.guid, nodes, true) :
        powered_ ? prepareConfig(original_, {}, scope_.guid, {}, false) : ConfigResult{{}, original_};
    if (!desired.error.isEmpty()) return {desired.error, {}, {}};
    if (desired.bytes == current.bytes && commit.isEmpty()) return {{}, original_, desired.bytes};
    const auto next = configHash(desired.bytes);
    if (!saveState(next, commit)) return {u"비교 복원 기록을 먼저 저장할 수 없습니다."_s, {}, {}};
    const bool checkpoint = !commit.isEmpty() && next != configHash(original_);
    const auto originalHash = scope_.originalHash.isEmpty() ? configHash(original_) : scope_.originalHash;
    const auto error = replaceConfig(scope_.path, scope_.backup, current.bytes, desired.bytes,
        checkpoint, originalHash, checkpoint ? &original_ : nullptr);
    if (!error.isEmpty()) return {error, {}, {}};
    const auto verified = readConfig(scope_.path);
    if (!verified.error.isEmpty() || verified.bytes != desired.bytes) return {changed, {}, {}};
    revision_ = next;
    if (!commit.isEmpty()) staged_ = desired.bytes;
    return {{}, original_, desired.bytes};
}

QString AuditionJournal::audition(const AuditionEdit& edit)
{
    if (edit.enabled)
        if (const auto error = validateComparison(edit.nodes); !error.isEmpty()) return error;
    return transition(edit, {}).error;
}

AuditionCommit AuditionJournal::stageCommit(const QJsonArray& nodes)
{
    if (const auto error = validateComparison(nodes); !error.isEmpty()) return {{error, {}, {}}, {}};
    const auto token = QUuid::createUuid().toString();
    return {transition({nodes, 0, true}, token), token};
}

QString AuditionJournal::confirmCommit()
{
    if (staged_.isEmpty()) return badRecord;
    const auto check = readConfig(scope_.path);
    if (!check.error.isEmpty() || check.bytes != staged_) return changed;
    if (const auto error = removeRecord(record_); !error.isEmpty()) return error;
    if (scope_.originalHash.isEmpty()) scope_.originalHash = configHash(original_);
    original_ = std::move(staged_);
    staged_.clear();
    powered_ = true;
    return {};
}

QString AuditionJournal::restore(const QJsonObject& committed)
{
    if (record_.isEmpty() || !plain(scope_.path) ||
        (installedConfigPath() != scope_.path && !scope_.snapshotPath.isEmpty())) return badRecord;
    if (!exists(record_))
    {
        const auto actual = readConfig(scope_.path);
        if (!actual.error.isEmpty()) return actual.error;
        if (actual.bytes == original_) return {};
        if (!staged_.isEmpty() || configHash(actual.bytes) != revision_) return changed;
        if (!saveState(revision_, {})) return badRecord;
    }
    return recover(record_, scope_.path, scope_.backup, committed);
}

QString AuditionJournal::recover(const QString& record, const QString& installedPath, const QString& backup,
    const QJsonObject& document)
{
    if (!exists(record)) return {};
    QFile file(record);
    if (installedPath.isEmpty() || !plain(installedPath) || !plain(record) || !file.open(QIODevice::ReadOnly) ||
        file.size() > JournalLimit) return badRecord;
    const auto bytes = file.read(JournalLimit + 1);
    file.close();
    if (bytes.size() > JournalLimit) return badRecord;
    const auto value = QJsonDocument::fromJson(bytes).object();
    const auto baseline = QByteArray::fromBase64Encoding(value.value("original").toString().toLatin1(),
        QByteArray::AbortOnBase64DecodingErrors);
    const auto originalHash = value.value("originalHash").toString().toLatin1();
    const auto current = value.value("current").toString().toLatin1();
    const auto pending = value.value("pending").toString().toLatin1();
    const auto token = value.value("commit").toString();
    const auto guid = value.value("guid").toString();
    const auto endpoint = value.value("endpoint").toString();
    const auto parsed = inspectManagedConfig(baseline.decoded);
    if (value.value("version").toInt() != 1 || value.value("path").toString() != installedPath ||
        !uuidValid(value.value("session").toString()) || !uuidValid(guid) ||
        !(endpoint.startsWith("O:") || endpoint.startsWith("I:")) || !value.value("powered").isBool() ||
        !baseline || !parsed.error.isEmpty() || parsed.blocks.contains(guid.toLower()) != value.value("powered").toBool() ||
        !hashValid(current) || !hashValid(pending) || originalHash != configHash(baseline.decoded) ||
        (!token.isEmpty() && !uuidValid(token))) return badRecord;
    const auto actual = readConfig(installedPath);
    if (!actual.error.isEmpty()) return actual.error;
    const auto hash = configHash(actual.bytes);
    const auto live = document.value("liveConfig").toObject();
    if (!token.isEmpty() && token == document.value("auditionCommit").toString())
    {
        if (live.value("path").toString() != installedPath || live.value("hash").toString().toLatin1() != pending ||
            !live.value("devices").toObject().contains(endpoint) || hash != pending) return changed;
        return removeRecord(record);
    }
    const auto documentHash = live.value("hash").toString().toLatin1();
    if ((!documentHash.isEmpty() && (live.value("path").toString() != installedPath || documentHash != originalHash)) ||
        (hash != originalHash && hash != current && hash != pending)) return changed;
    if (hash != originalHash)
    {
        const auto outside = [&](const QByteArray& config) {
            auto stripped = prepareConfig(config, {}, guid, {}, false);
            if (!stripped.error.isEmpty()) return QByteArray{};
            while (stripped.bytes.endsWith('\n')) stripped.bytes.chop(1);
            return stripped.bytes;
        };
        const auto untouched = outside(baseline.decoded);
        if (untouched.isEmpty() || untouched != outside(actual.bytes)) return changed;
        const auto error = replaceConfig(installedPath, backup, actual.bytes, baseline.decoded, false);
        if (!error.isEmpty()) return error;
        const auto restored = readConfig(installedPath);
        if (!restored.error.isEmpty() || restored.bytes != baseline.decoded) return badRecord;
    }
    return removeRecord(record);
}
}
