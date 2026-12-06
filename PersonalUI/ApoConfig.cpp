#include "ApoConfig.h"
#ifdef Q_OS_WIN
#include "../Manager/DevLifecycleLock.h"
#endif
#include "TrustedVst.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace Qt::StringLiterals;

namespace
{
constexpr int FileLimit = 1024 * 1024;
const QByteArray marker = "# personalAPO managed blocks v1\n";

bool validNumber(double number, double low, double high)
{
    return std::isfinite(number) && number >= low && number <= high;
}

QByteArray number(double value)
{
    return QByteArray::number(value, 'f', 6);
}

bool editorLine(QByteArray& bytes, const QString& command, const QJsonValue& value)
{
    if (!value.isString()) return false;
    const auto text = value.toString();
    static const QString numeric = QStringLiteral(R"([-+]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][-+]?[0-9]+)?)");
    const auto matches = [&](const QString& syntax) {
        return QRegularExpression(QStringLiteral(R"(\A)") + syntax + QStringLiteral(R"(\z)")).match(text).hasMatch();
    };
    if (text.size() > FileLimit || text.contains('\r') || text.contains('\n') || text.contains(QChar::Null)) return false;
    if (command == "GraphicEQ")
    {
        if (text.isEmpty()) return true;
        double previous = 0;
        for (const auto& pair : text.split("; "))
        {
            const auto fields = pair.split(' ');
            if (fields.size() != 2) return false;
            bool hzOk{}, gainOk{};
            const auto hz = fields.at(0).toDouble(&hzOk);
            const auto gain = fields.at(1).toDouble(&gainOk);
            if (!hzOk || !gainOk || !validNumber(hz, 0.000001, 1000000) || hz <= previous ||
                !validNumber(gain, -1000, 1000)) return false;
            previous = hz;
        }
    }
    else if (command == "Preamp")
    {
        if (!matches(numeric + " dB") || !validNumber(text.section(' ', 0, 0).toDouble(), -100, 100)) return false;
    }
    else if (command == "Delay")
    {
        if (!matches(numeric + " (?:ms|samples)") ||
            !validNumber(text.section(' ', 0, 0).toDouble(), 0, 1000000)) return false;
    }
    else if (command == "Filter")
    {
        if (!matches(QString("ON (?:LPQ?|HPQ?|BP|NO|AP|PK|LSC?|HSC?)(?: %1 dB)? Fc %1 Hz"
            "(?: Gain %1 dB)?(?: Q %1| BW Oct %1)?").arg(numeric))) return false;
        static const auto quantities = QRegularExpression(numeric);
        auto numbers = quantities.globalMatch(text);
        while (numbers.hasNext())
        {
            bool ok{};
            const auto number = numbers.next().captured().toDouble(&ok);
            if (!ok || !validNumber(number, -1000000, 1000000)) return false;
        }
        const auto frequency = text.section(" Fc ", 1).section(' ', 0, 0).toDouble();
        if (frequency <= 0 || (text.contains(" Q ") && text.section(" Q ", 1).toDouble() <= 0) ||
            (text.contains(" BW Oct ") && text.section(" BW Oct ", 1).toDouble() <= 0)) return false;
    }
    else return false;
    bytes += command.toLatin1() + ": " + text.toLatin1() + '\n';
    return true;
}

bool appendFilter(QByteArray& bytes, const QJsonObject& filter)
{
    if (filter.contains("enabled") && !filter.value("enabled").isBool()) return false;
    if (!filter.value("enabled").toBool(true)) return true;
    if (filter.contains("editorParameters")) return editorLine(bytes, "Filter", filter.value("editorParameters"));
    const int type = filter.value("type").toInt(-1);
    const double hz = filter.value("hz").toDouble(-1);
    const double gain = filter.value("gain").toDouble(0);
    const double q = filter.value("q").toDouble(-1);
    if (type < 0 || type > 7 || !validNumber(hz, 20, 20000) || !validNumber(gain, -24, 24) ||
        !validNumber(q, 0.1, 30)) return false;
    const char* types[]{"LPQ","HPQ","BP","NO","AP","PK","LS","HS"};
    bytes += QByteArray("Filter: ON ") + types[type] + " Fc " + number(hz) + " Hz";
    if (type >= 5) bytes += " Gain " + number(gain) + " dB";
    bytes += " Q " + number(q) + '\n';
    return true;
}


}

namespace
{
QString installedFile(const wchar_t* value, const QString& name)
{
#ifdef Q_OS_WIN
    wchar_t path[32768]{};
    DWORD size = sizeof(path);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", value,
            RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, path, &size) != ERROR_SUCCESS) return {};
    const QString directory = QDir::fromNativeSeparators(QString::fromWCharArray(path));
    if (!QRegularExpression("^[a-zA-Z]:/").match(directory).hasMatch()) return {};
    const auto drive = directory.left(3).toStdWString();
    if (GetDriveTypeW(drive.c_str()) != DRIVE_FIXED) return {};
    const QFileInfo info(QDir(directory).filePath(name));
    if (!info.isFile() || info.isSymLink()) return {};
    const auto canonical = info.canonicalFilePath();
    if (!QRegularExpression("^[a-zA-Z]:/").match(canonical).hasMatch()) return {};
    const auto canonicalDrive = canonical.left(3).toStdWString();
    return GetDriveTypeW(canonicalDrive.c_str()) == DRIVE_FIXED ? canonical : QString{};
#else
    Q_UNUSED(value);
    Q_UNUSED(name);
    return {};
#endif
}
}

const QStringList& ui::standardChannels()
{
    static const QStringList channels{"L", "R", "C", "LFE", "RL", "RR", "RC", "SL", "SR"};
    return channels;
}

QString ui::installedConfigPath()
{
    return installedFile(L"ConfigPath", "config.txt");
}

QString ui::installedSelectorPath()
{
    return installedFile(L"InstallPath", "DeviceSelector.exe");
}

QString ui::installedDevSelectorPath()
{
#ifdef Q_OS_WIN
    DWORD marker{}, size = sizeof(marker);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\EqualizerAPO", L"PersonalApoDev",
            RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &marker, &size) != ERROR_SUCCESS || marker != 1)
        return {};
    wchar_t directory[32768]{};
    size = sizeof(directory);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion",
            L"ProgramFilesDir", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, directory, &size) != ERROR_SUCCESS)
        return {};
    const auto expected = QDir(QDir::fromNativeSeparators(QString::fromWCharArray(directory)))
        .filePath("personalAPO-Dev/bin/DeviceSelector.exe");
    const auto installed = installedSelectorPath();
    if (installed.compare(expected, Qt::CaseInsensitive) == 0) return installed;
#endif
    return {};
}

ui::ConfigResult ui::readConfig(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > FileLimit)
        return {u"설정 파일을 읽을 수 없거나 크기 제한을 초과했습니다."_s, {}};
    auto bytes = file.read(FileLimit + 1);
    if (file.error() != QFile::NoError || bytes.size() > FileLimit)
        return {u"설정 파일을 읽지 못했습니다."_s, {}};
    return {{}, bytes};
}

QByteArray ui::configHash(const QByteArray& bytes)
{
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
}

ui::ManagedConfig ui::inspectManagedConfig(const QByteArray& bytes)
{
    static const QRegularExpression startPattern(QStringLiteral(
        R"(\A# begin personalAPO (\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\})\z)"));
    static const QSet<QByteArray> commands{"Preamp", "Filter", "GraphicEQ", "Channel", "Copy", "Delay", "Convolution", "VSTPlugin"};
    const auto invalid = [] { return ManagedConfig{u"기존 APO 명령 또는 손상된 관리 블록이 있습니다. 원본을 유지합니다."_s, false, {}}; };
    ManagedConfig result;
    if (bytes.size() > FileLimit || bytes.contains('\0')) return invalid();
    QString key;
    ManagedBlock block;
    bool deviceLine = false;
    for (qsizetype offset = 0; offset < bytes.size();)
    {
        const auto start = offset;
        const auto newline = bytes.indexOf('\n', offset);
        offset = newline < 0 ? bytes.size() : newline + 1;
        auto line = bytes.mid(start, (newline < 0 ? bytes.size() : newline) - start);
        if (line.endsWith('\r')) line.chop(1);
        if (start == 0 && line.startsWith("\xef\xbb\xbf")) line.remove(0, 3);
        if (line.contains('\r')) return invalid();
        const auto trimmed = line.trimmed();
        if (key.isEmpty())
        {
            if (trimmed == marker.trimmed())
            {
                if (result.managed) return invalid();
                result.managed = true;
            }
            else if (trimmed.startsWith("# begin personalAPO") || trimmed.startsWith("# end personalAPO"))
            {
                const auto match = startPattern.match(QString::fromLatin1(line));
                if (!result.managed || !match.hasMatch()) return invalid();
                key = match.captured(1).toLower();
                if (result.blocks.contains(key)) return invalid();
                block = {start, 0, {}};
                deviceLine = true;
            }
            else if (!trimmed.isEmpty() && !trimmed.startsWith('#')) return invalid();
        }
        else if (deviceLine)
        {
            if (line.toLower() != "device: " + key.toLatin1()) return invalid();
            deviceLine = false;
        }
        else if (line.toLower() == "# end personalapo " + key.toLatin1())
        {
            block.end = offset;
            result.blocks.insert(key, block);
            key.clear();
        }
        else
        {
            if (trimmed.startsWith("# begin personalAPO") || trimmed.startsWith("# end personalAPO") ||
                trimmed == marker.trimmed()) return invalid();
            if (!trimmed.isEmpty() && !trimmed.startsWith('#'))
            {
                const auto colon = trimmed.indexOf(':');
                if (colon < 1 || !commands.contains(trimmed.left(colon)) || trimmed.mid(colon + 1).trimmed().isEmpty())
                    return invalid();
            }
            block.commands += line + '\n';
        }
    }
    return key.isEmpty() ? result : invalid();
}

ui::ConfigResult ui::prepareConfig(const QByteArray& current, const QByteArray& expectedHash,
    const QString& guid, const QJsonArray& nodes, bool enabled)
{
    static const QRegularExpression guidPattern(
        "\\A\\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\\}\\z");
    if (!guidPattern.match(guid).hasMatch()) return {u"장치 GUID를 확인할 수 없습니다."_s, {}};
    if (!expectedHash.isEmpty() && configHash(current) != expectedHash)
        return {u"설정이 외부에서 변경되어 적용을 중단했습니다."_s, {}};
    const auto managed = inspectManagedConfig(current);
    if (!managed.error.isEmpty()) return {managed.error, {}};
    if (!expectedHash.isEmpty() && !managed.managed)
        return {u"관리 설정 표식을 확인할 수 없습니다."_s, {}};

    const QByteArray key = guid.toLower().toLatin1();
    const QByteArray begin = "# begin personalAPO " + key + '\n';
    const QByteArray end = "# end personalAPO " + key + '\n';
    QByteArray block;
    if (enabled)
    {
        block = begin + "Device: " + key + '\n';
        for (const auto& value : nodes)
        {
            const auto node = value.toObject();
            if (node.contains("enabled") && !node.value("enabled").isBool())
                return {u"노드의 활성 상태를 확인할 수 없습니다."_s, {}};
            if (!node.value("enabled").toBool(true)) continue;
            const auto kind = node.value("kind").toInt(-1);
            if ((kind == 0 || kind == 2 || kind == 6) && node.contains("editorParameters"))
            {
                const auto command = kind == 0 ? "Preamp" : kind == 2 ? "GraphicEQ" : "Delay";
                if (!editorLine(block, command, node.value("editorParameters")))
                    return {u"원본 편집기의 명령 값이 유효하지 않습니다."_s, {}};
            }
            else if (kind == 0 && (!node.contains("gain") || node.value("gain").isDouble()) && validNumber(node.value("gain").toDouble(0), -100, 30))
                block += "Preamp: " + number(node.value("gain").toDouble()) + " dB\n";
            else if ((kind == 1 || kind == 3) && !node.contains("text") && (!node.contains("filters") || node.value("filters").isArray()))
            {
                for (const auto& filter : node.value("filters").toArray())
                    if (!filter.isObject() || !appendFilter(block, filter.toObject()))
                        return {u"유효하지 않은 EQ 필터가 있습니다."_s, {}};
            }
            else if (kind == 2 && node.value("points").isArray() && !node.contains("text"))
            {
                QByteArray points;
                double previous = 0;
                for (const auto& pointValue : node.value("points").toArray())
                {
                    const auto point = pointValue.toObject();
                    const double hz = point.value("hz").toDouble(-1);
                    const double gain = point.value("gain").toDouble(100);
                    if (!validNumber(hz, 20, 20000) || hz <= previous || !validNumber(gain, -24, 24))
                        return {u"그래픽 EQ 주파수는 중복 없이 오름차순이어야 합니다."_s, {}};
                    if (!points.isEmpty()) points += "; ";
                    points += number(hz) + ' ' + number(gain);
                    previous = hz;
                }
                if (!points.isEmpty()) block += "GraphicEQ: " + points + '\n';
            }
            else if (kind == 4 && node.value("channels").isArray() && !node.contains("text"))
            {
                QStringList chosen;
                for (const auto& channel : node.value("channels").toArray())
                {
                    const auto id = channel.toString();
                    if (!standardChannels().contains(id) || chosen.contains(id))
                        return {u"지원하지 않는 채널 선택 값이 있습니다."_s, {}};
                    chosen.append(id);
                }
                block += "Channel: " + (chosen.isEmpty() ? QByteArray("all") : chosen.join(' ').toLatin1()) + '\n';
            }
            else if (kind == 5 && node.value("matrix").isObject() && !node.contains("text"))
            {
                if (node.contains("importedCopy"))
                {
                    const auto copy = node.value("importedCopy").toString();
                    static const QRegularExpression syntax(R"(\A(?:[A-Z]+=[-+A-Z0-9.eE*]+(?: *[+-] *[-+A-Z0-9.eE*]+)* *)(?:[A-Z]+=[-+A-Z0-9.eE*]+(?: *[+-] *[-+A-Z0-9.eE*]+)* *)*\z)");
                    if (copy.contains('\n') || copy.contains('\r') || !syntax.match(copy).hasMatch()) return {u"지원하지 않는 Copy 명령입니다."_s, {}};
                    block += "Copy: " + copy.toLatin1() + '\n';
                    continue;
                }
                const auto matrix = node.value("matrix").toObject();
                QByteArray assignments;
                for (auto row = matrix.begin(); row != matrix.end(); ++row)
                {
                    if (!standardChannels().contains(row.key()) || !row.value().isObject())
                        return {u"지원하지 않는 믹싱 대상 채널입니다."_s, {}};
                    const auto factors = row.value().toObject();
                    QByteArray terms;
                    for (auto input = factors.begin(); input != factors.end(); ++input)
                    {
                        const auto coefficient = input.value().toDouble(1000);
                        if (!standardChannels().contains(input.key()) || !validNumber(coefficient, -100, 100))
                            return {u"지원하지 않는 믹싱 소스 또는 계수입니다."_s, {}};
                        if (coefficient == 0) continue;
                        if (!terms.isEmpty()) terms += '+';
                        terms += number(coefficient) + '*' + input.key().toLatin1();
                    }
                    if (!terms.isEmpty()) assignments += ' ' + row.key().toLatin1() + '=' + terms;
                }
                if (!assignments.isEmpty()) block += "Copy:" + assignments + '\n';
            }
            else if (kind == 6 && node.value("delayMs").isDouble() &&
                validNumber(node.value("delayMs").toDouble(), 0, 1000) && !node.contains("text"))
                block += "Delay: " + number(node.value("delayMs").toDouble()) + " ms\n";
            else if (kind == 7)
            {
                const auto reference = node.value("referencePath").toString();
                if (reference.isEmpty() && !node.contains("text")) continue;
                const bool safeText = reference == reference.trimmed() && !reference.contains(QChar::Null) &&
                    !reference.contains('\n') && !reference.contains('\r');
                const QFileInfo file(reference);
                const auto path = file.canonicalFilePath();
                if (!safeText || !file.isAbsolute() || !file.isFile() || !file.isReadable() || path.isEmpty() ||
                    path.contains('\n') || path.contains('\r') ||
                    !(QStringList{"wav", "flac"}.contains(file.suffix().toLower())))
                    return {u"읽을 수 있는 로컬 WAV 또는 FLAC 임펄스 응답 파일을 선택하세요."_s, {}};
#ifdef Q_OS_WIN
                const auto drive = path.left(3).toStdWString();
                if (!QRegularExpression("^[A-Za-z]:/").match(path).hasMatch() ||
                    GetDriveTypeW(drive.c_str()) != DRIVE_FIXED)
                    return {u"고정 로컬 드라이브의 임펄스 응답 파일을 선택하세요."_s, {}};
#endif
                block += "Convolution: " + QDir::toNativeSeparators(path).toUtf8() + '\n';
            }
            else if (kind == 8)
            {
                const auto plugin = node.value("pluginFile").toString();
                const auto state = node.value("pluginState").toString();
                const auto path = trustedPluginPath(plugin);
                if (path.isEmpty() ||
                    (node.contains("pluginState") && !node.value("pluginState").isString()) || !validPluginState(state))
                    return {u"VST2 x64 파일을 보호된 폴더에서 검증·승인하고 설정을 확인하세요: %1"_s.arg(plugin), {}};
                block += "VSTPlugin: Library \"" + QDir::toNativeSeparators(path).toUtf8() + '"';
                if (!state.isEmpty()) block += ' ' + state.toUtf8();
                block += '\n';
            }
            else if (kind == 10) continue;
            else return {u"라이브 변환을 지원하지 않는 활성 노드가 있습니다. 초안과 원본은 유지됩니다."_s, {}};
        }
        block += end;
    }

    auto next = current;
    if (!managed.managed)
    {
        if (!next.isEmpty() && !next.endsWith('\n')) next += '\n';
        next += marker;
    }
    const auto existing = managed.blocks.constFind(QString::fromLatin1(key));
    if (existing != managed.blocks.cend())
        next.replace(existing->start, existing->end - existing->start, block);
    else if (!block.isEmpty())
    {
        if (!next.endsWith('\n')) next += '\n';
        next += block;
    }
    if (next.size() > FileLimit) return {u"생성한 설정이 크기 제한을 초과했습니다."_s, {}};
    const auto verified = inspectManagedConfig(next);
    if (!verified.error.isEmpty()) return {verified.error, {}};
    return {{}, next};
}

namespace
{
QString pruneBackups(const QString& directory, const QByteArray& originalHash)
{
    if (originalHash.size() != 64 || QByteArray::fromHex(originalHash).toHex() != originalHash)
        return u"최초 원본 백업을 식별할 수 없어 정리를 중단했습니다."_s;
    const auto pinned = QDir(directory).filePath(QString::fromLatin1(originalHash) + ".txt");
    const auto original = ui::readConfig(pinned);
    if (QFileInfo(pinned).isSymLink() || !original.error.isEmpty() || ui::configHash(original.bytes) != originalHash)
        return u"최초 원본 백업을 확인할 수 없어 정리를 중단했습니다."_s;
    static const QRegularExpression name(R"(\A[0-9a-f]{64}\.txt\z)");
    int retained = 0;
    for (const auto& file : QDir(directory).entryInfoList({"*.txt"}, QDir::Files | QDir::NoSymLinks, QDir::Time))
    {
        if (!name.match(file.fileName()).hasMatch() || file.completeBaseName().toLatin1() == originalHash ||
            QFileInfo::exists(QDir(directory).filePath(file.completeBaseName() + ".original"))) continue;
        const auto contents = ui::readConfig(file.absoluteFilePath());
        if (!contents.error.isEmpty() || ui::configHash(contents.bytes) != file.completeBaseName().toLatin1()) continue;
        if (++retained > 5 && !QFile::remove(file.absoluteFilePath()))
            return u"오래된 백업 일부를 삭제하지 못했습니다."_s;
    }
    return {};
}
}

QString ui::cleanConfigBackups(const QString& directory, const QByteArray& originalHash)
{
    QLockFile lock(directory + "/live-config.lock");
    if (!lock.tryLock(0)) return u"설정 잠금을 확보하지 못했습니다."_s;
    return pruneBackups(directory, originalHash);
}

QString ui::replaceConfig(const QString& path, const QString& backupDirectory,
    const QByteArray& current, const QByteArray& next, bool checkpoint, const QByteArray& originalHash,
    const QByteArray* checkpointContents)
{
#ifdef Q_OS_WIN
    manager::DevLifecycleLock lifecycle;
    if (!lifecycle) return u"장치 등록 또는 복구가 진행 중입니다. 완료 후 다시 적용하세요."_s;
#endif
    QLockFile lock(backupDirectory + "/live-config.lock");
    if (!QDir().mkpath(backupDirectory) || !lock.tryLock(0)) return u"백업 폴더 또는 설정 잠금을 확보하지 못했습니다."_s;
    const auto unchanged = [&] {
        const auto actual = readConfig(path);
        return actual.error.isEmpty() && actual.bytes == current;
    };
    if (!unchanged()) return u"설정이 외부에서 변경되어 적용을 중단했습니다."_s;
    if (current == next && !checkpointContents) return {};
    const auto& contents = checkpointContents ? *checkpointContents : current;
    if (checkpoint)
    {
        const auto backupPath = backupDirectory + '/' + QString::fromLatin1(configHash(contents)) + ".txt";
        if (QFileInfo(backupPath).isSymLink()) return u"백업 경로를 확인할 수 없습니다."_s;
        if (QFileInfo::exists(backupPath))
        {
            const auto previous = readConfig(backupPath);
            if (!previous.error.isEmpty() || previous.bytes != contents) return u"동일 이름의 백업이 손상되었습니다."_s;
        }
        else
        {
            QSaveFile backup(backupPath);
            if (!backup.open(QIODevice::WriteOnly) || backup.write(contents) != contents.size() || !backup.commit())
                return u"원본 백업에 실패했습니다. 설정 파일은 교체하지 않았습니다."_s;
        }
    }

    if (checkpoint && originalHash == configHash(contents))
    {
        const auto marker = QDir(backupDirectory).filePath(QString::fromLatin1(originalHash) + ".original");
        if (!QFileInfo::exists(marker))
        {
            QSaveFile pin(marker);
            if (!pin.open(QIODevice::WriteOnly) || !pin.commit())
                return u"최초 원본 백업 보호 표시를 저장하지 못했습니다."_s;
        }
    }

    if (current == next) return {};
    QSaveFile target(path);
    if (!target.open(QIODevice::WriteOnly) || target.write(next) != next.size())
        return u"임시 설정 파일을 작성할 수 없습니다. 설정 폴더의 쓰기 권한을 확인하세요. (%1)"_s.arg(target.errorString());
    if (!unchanged()) return u"설정이 외부에서 변경되어 적용을 중단했습니다."_s;
    if (!target.commit()) return u"설정 파일 교체 실패 · 백업을 확인하세요. (%1)"_s.arg(target.errorString());
    if (checkpoint && !originalHash.isEmpty()) pruneBackups(backupDirectory, originalHash);
    return {};
}
