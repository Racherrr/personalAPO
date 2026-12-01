#include "TrustedVst.h"
#include "ApoConfig.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QtEndian>
#include <cmath>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

QString ui::protectedVstRoot()
{
    const auto selector = installedDevSelectorPath();
    return selector.isEmpty() ? QString{} : QFileInfo(selector).absoluteDir().filePath("VSTPlugins");
}

QString ui::trustedPluginPath(const QString& relative)
{
#ifdef Q_OS_WIN
    static const QRegularExpression relativeDll(R"(\A[A-Za-z0-9_ -]+(?:/[A-Za-z0-9_ -]+)*\.[dD][lL][lL]\z)");
    auto path = protectedVstRoot();
    if (path.isEmpty()) return {};
    auto name = QDir::fromNativeSeparators(relative);
    if (QDir::isAbsolutePath(name)) name = QDir(path).relativeFilePath(name);
    if (!relativeDll.match(name).hasMatch()) return {};
    const auto trusted = [](const QString& file) {
        const auto attributes = GetFileAttributesW(QDir::toNativeSeparators(file).toStdWString().c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
    };
    if (!trusted(path)) return {};
    for (const auto& part : name.split('/'))
    {
        path = QDir(path).filePath(part);
        if (!trusted(path)) return {};
    }
    return isVst2X64File(path) ? path : QString{};
#else
    Q_UNUSED(relative);
    return {};
#endif
}

bool ui::isVst2X64File(const QString& path)
{
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) return false;
    const auto read = [&](quint64 offset, qsizetype size) {
        if (offset > static_cast<quint64>(file.size()) || !file.seek(static_cast<qint64>(offset))) return QByteArray{};
        return file.read(size);
    };
    const auto word = [](const QByteArray& bytes, qsizetype offset) {
        return qFromLittleEndian<quint16>(bytes.constData() + offset);
    };
    const auto dword = [](const QByteArray& bytes, qsizetype offset) {
        return qFromLittleEndian<quint32>(bytes.constData() + offset);
    };
    const auto dos = read(0, 64);
    if (dos.size() != 64 || !dos.startsWith("MZ")) return false;
    const quint64 header = dword(dos, 60);
    const auto coff = read(header, 24);
    if (coff.size() != 24 || !coff.startsWith(QByteArray("PE\0\0", 4)) || word(coff, 4) != 0x8664 ||
        !(word(coff, 22) & 0x2000)) return false;
    const auto count = word(coff, 6);
    const auto optionalSize = word(coff, 20);
    if (count == 0 || count > 96 || optionalSize < 120) return false;
    const auto optional = read(header + 24, 120);
    const auto sections = read(header + 24 + optionalSize, 40 * count);
    if (optional.size() != 120 || word(optional, 0) != 0x20b || !dword(optional, 108) ||
        sections.size() != 40 * count) return false;
    const auto readRva = [&](quint64 address, qsizetype size) {
        if (!address) return QByteArray{};
        for (int section = 0; section < count; ++section)
        {
            const int entry = section * 40;
            const auto rva = dword(sections, entry + 12);
            const auto length = dword(sections, entry + 16);
            if (address >= rva && address - rva + size <= length)
                return read(dword(sections, entry + 20) + (address - rva), size);
        }
        return QByteArray{};
    };
    const auto exports = readRva(dword(optional, 112), 40);
    if (exports.size() != 40) return false;
    const auto names = dword(exports, 24);
    if (!names || names > 65536) return false;
    const auto addresses = readRva(dword(exports, 32), names * 4);
    if (addresses.size() != qsizetype(names) * 4) return false;
    for (quint32 i = 0; i < names; ++i)
        if (readRva(dword(addresses, i * 4), 14) == QByteArray("VSTPluginMain\0", 14)) return true;
    return false;
}

bool ui::validPluginState(const QString& state)
{
    if (state.size() > 1024 * 1024 || state.contains(QChar::Null) || state.contains('\r') || state.contains('\n')) return false;
    if (state.isEmpty()) return true;
    static const QRegularExpression pair(R"re(\G(?:"((?:[^"]|"")+)"|([^ "\t]+)) +(?:"([^"]+)"|([^ "\t]+))(?: +|\z))re");
    static const QRegularExpression base64(R"(\A[A-Za-z0-9+/]+={0,2}\z)");
    qsizetype offset = 0;
    QSet<QString> keys;
    while (offset < state.size())
    {
        const auto m = pair.match(state, offset);
        if (!m.hasMatch()) return false;
        auto key = m.captured(1).isEmpty() ? m.captured(2) : m.captured(1).replace("\"\"", "\"");
        const auto value = m.captured(3).isEmpty() ? m.captured(4) : m.captured(3);
        if (key == "Library" || keys.contains(key)) return false;
        keys.insert(key);
        bool ok{};
        const auto number = value.toFloat(&ok);
        if (key == "ChunkData" ? !base64.match(value).hasMatch() : (!ok || !std::isfinite(number))) return false;
        offset = m.capturedEnd();
    }
    return true;
}
