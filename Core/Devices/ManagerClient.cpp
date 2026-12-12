#include "ManagerClient.h"
#include <QDir>
#include <QFile>
#include <QStringDecoder>
#include <algorithm>
#ifdef Q_OS_WIN
#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <wrl/client.h>
#endif

using namespace Qt::StringLiterals;

namespace ui
{
static unsigned sendRequest(manager::UiRequest request, unsigned value)
{
#if defined(Q_OS_WIN)
    const auto target = FindWindowW(manager::ManagerWindowClass, nullptr);
    static const auto message = RegisterWindowMessageW(manager::UiMessageName);
    DWORD_PTR reply{};
    if (target && message && SendMessageTimeoutW(target, message, request, value,
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 700, &reply))
        return static_cast<unsigned>(reply);
#else
    Q_UNUSED(request);
    Q_UNUSED(value);
#endif
    return manager::Unavailable;
}

manager::UiReply requestManager(manager::UiRequest request)
{
    return static_cast<manager::UiReply>(sendRequest(request, 0));
}

unsigned readCycleShortcut() { return sendRequest(manager::ReadCycleShortcut, 0); }

manager::UiReply setCycleShortcut(unsigned value)
{
    return static_cast<manager::UiReply>(sendRequest(manager::SetCycleShortcut, value));
}

std::optional<manager::MigrationReply> requestMigration(QChar action, const QString& token, quintptr sender)
{
#ifdef Q_OS_WIN
    const auto target = FindWindowW(manager::ManagerWindowClass, nullptr);
    auto packet = (action + token).toStdWString();
    if (target && packet.size() == 39)
    {
        COPYDATASTRUCT data{manager::MigrationMessage, static_cast<DWORD>(packet.size() * sizeof(wchar_t)), packet.data()};
        DWORD_PTR reply{};
        if (SendMessageTimeoutW(target, WM_COPYDATA, sender, reinterpret_cast<LPARAM>(&data),
            SMTO_ABORTIFHUNG | SMTO_BLOCK, 15000, &reply) && reply <= manager::MigrationCancelled)
            return static_cast<manager::MigrationReply>(reply);
    }
#else
    Q_UNUSED(action);
    Q_UNUSED(token);
    Q_UNUSED(sender);
#endif
    return std::nullopt;
}

ManagerSnapshot readManager(const QString& path)
{
    ManagerSnapshot state;
    QByteArray bytes;
#ifdef Q_OS_WIN
    if (!FindWindowW(manager::ManagerWindowClass, nullptr)) return state;
    const auto native = QDir::toNativeSeparators(path).toStdWString();
    HANDLE file = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return state;
    LARGE_INTEGER size{};
    DWORD count{};
    bool read = false;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= 1024 * 1024)
    {
        bytes.resize(static_cast<qsizetype>(size.QuadPart));
        read = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) &&
            count == static_cast<DWORD>(bytes.size());
    }
    CloseHandle(file);
    if (!read) return state;
#else
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) return state;
    bytes = file.readAll();
#endif
    QStringDecoder decode(QStringDecoder::Utf16LE);
    const auto lines = QString(decode(bytes)).split(u'\n');
    if (lines.isEmpty() || (lines.first() != "personalAPO-status-v1" && lines.first() != "personalAPO-status-v2") || decode.hasError()) return state;
    for (const auto& line : lines)
    {
        const auto fields = line.split(u'\t');
        if ((fields.size() == 7 || fields.size() == 8) && fields[0] == "D" && (fields[1] == "O" || fields[1] == "I"))
            state.devices.push_back({fields[1] + ':' + fields[2], fields[3], fields[4],
                fields[5] == "1", fields[6] == "1", fields.value(7)});
        else if (fields.size() == 9 && fields[0] == "M" && (fields[1] == "I" || fields[1] == "O"))
            state.migration = {fields[2], fields[3], fields[1] + ':' + fields[4], fields[5],
                fields[1] + ':' + fields[6], fields[7], fields[8]};
        else if (line == "R\t1") state.registrationReady = true;
        else if (line.startsWith("S\t")) state.status += line.mid(2) + '\n';
    }
    state.ready = true;
    return state;
}

// One read per output on editor open. No loopback stream or periodic polling.
QString playingOutput(const ManagerSnapshot& snapshot)
{
#ifdef Q_OS_WIN
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator.GetAddressOf())))) return {};
    QString strongest;
    float peak = 0;
    for (const auto& endpoint : snapshot.devices)
    {
        if (!endpoint.key.startsWith("O:")) continue;
        Microsoft::WRL::ComPtr<IMMDevice> device;
        Microsoft::WRL::ComPtr<IAudioMeterInformation> meter;
        float level{};
        if (SUCCEEDED(enumerator->GetDevice(endpoint.key.mid(2).toStdWString().c_str(), device.GetAddressOf())) &&
            SUCCEEDED(device->Activate(__uuidof(IAudioMeterInformation), CLSCTX_INPROC_SERVER, nullptr,
                reinterpret_cast<void**>(meter.GetAddressOf()))) && SUCCEEDED(meter->GetPeakValue(&level)) &&
            level > 0 && (level > peak || (level == peak && endpoint.isDefault)))
        {
            strongest = endpoint.key;
            peak = level;
        }
    }
    return strongest;
#else
    Q_UNUSED(snapshot);
    return {};
#endif
}

// Called on the COM-initialized Qt GUI thread for preset cycling only.
bool defaultOutputMatches(const QString& key)
{
#ifdef Q_OS_WIN
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator;
    Microsoft::WRL::ComPtr<IMMDevice> device;
    LPWSTR id{};
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(enumerator.GetAddressOf()))) ||
        FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, device.GetAddressOf())) ||
        FAILED(device->GetId(&id))) return false;
    const auto matches = key == "O:" + QString::fromWCharArray(id);
    CoTaskMemFree(id);
    return matches;
#else
    return false;
#endif
}

QString availableEndpoint(const ManagerSnapshot& snapshot, const QString& id, bool enabled)
{
    if (enabled && !snapshot.registrationReady) return QString{};
    const auto selected = std::find_if(snapshot.devices.cbegin(), snapshot.devices.cend(),
        [&](const Endpoint& device) { return device.key == id; });
    if (selected == snapshot.devices.cend() || selected->slot != u"연결 확인"_s ||
        selected->guid.isEmpty()) return QString{};
    const auto matches = std::count_if(snapshot.devices.cbegin(), snapshot.devices.cend(),
        [&](const Endpoint& device) { return device.guid.compare(selected->guid, Qt::CaseInsensitive) == 0; });
    return matches == 1 ? selected->guid : QString{};
}
}
