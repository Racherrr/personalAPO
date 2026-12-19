#include "PersonalUI/MainWindow.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QFontDatabase>
#include <QTemporaryDir>
#include "Manager/CycleShortcut.h"
#include "Core/Config/ApoConfig.h"
#include "Core/Config/AtomicFile.h"
#include "Core/Settings/SettingsStore.h"
#include <cstdio>

// Exercise the real background request, transaction and rollback with synthetic device APIs.
namespace ui
{
QString configFile;
bool isDefault = true;
QString installedConfigPath() { return configFile; }
QString mockPlaying;
QString playingOutput(const ManagerSnapshot&) { return mockPlaying; }
bool defaultOutputMatches(const QString& id) { return isDefault && id == "O:one"; }
manager::UiReply requestManager(manager::UiRequest request)
{
    return request == manager::ReadCycle ? manager::CycleOn : manager::Unavailable;
}
unsigned readCycleShortcut() { return VK_F13; }
manager::UiReply setCycleShortcut(unsigned) { return manager::Unavailable; }
std::optional<manager::MigrationReply> requestMigration(QChar, const QString&, quintptr) { return {}; }
ManagerSnapshot readManager(const QString&)
{
    ManagerSnapshot state;
    state.ready = state.registrationReady = true;
    state.devices = {{"O:one", "USB DAC", {}, true, false, "{10000000-0000-0000-0000-000000000000}"}};
    return state;
}
QString availableEndpoint(const ManagerSnapshot& state, const QString& id, bool)
{
    return state.devices.first().key == id ? state.devices.first().guid : QString{};
}
}

static bool checkCycle()
{
    using namespace ui;
    QTemporaryDir temp;
    if (!temp.isValid()) return false;
    configFile = temp.filePath("config.txt");
    const auto draft = temp.filePath("ui-drafts.json");
    const QByteArray original = "# Original\n";
    const QJsonArray nodes{QJsonObject{{"kind", 0}, {"gain", -4}}};
    const QJsonObject output{{"cycle", QJsonArray{"Base"}}};
    const QJsonObject document{{"version", 1}, {"devices", QJsonObject{{"O:one", output}}},
        {"presets", QJsonObject{{"Base", QJsonObject{{"nodes", nodes}}}}}};
    if (!writeAtomicFile(configFile, original) || !writeJson(draft, document)) return false;

    Window editor(temp.path(), temp.filePath("snapshot"), true);
    const auto cycle = [&](const QString& message) {
        editor.activate("--cycle");
        const auto* notice = editor.findChild<QLabel*>("cycleNotice");
        if (notice && notice->text().contains(message) && !editor.isVisible()) return true;
        if (notice) std::fprintf(stderr, "Cycle: %s\n", qPrintable(notice->text()));
        return false;
    };
    const auto blocked = QStringLiteral("프리셋 전환 보류");
    const auto backup = temp.filePath("config-backups/" + QString::fromLatin1(configHash(original)) + ".txt");
    isDefault = false;
    if (!cycle(blocked) || readConfig(configFile).bytes != original) return false;
    isDefault = true;
    if (!cycle("1 / 2") || readConfig(backup).bytes != original) return false;
    const auto on = readConfig(configFile).bytes;
    const auto saved = readJson(draft).object();
    if (!on.contains("Preamp: -4.000000 dB") || saved.value("lastBackupOriginal").toString().toLatin1() != configHash(original)) return false;

    const auto handle = CreateFileW(draft.toStdWString().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const auto rolledBack = cycle(QStringLiteral("이전 설정을 유지합니다"));
    CloseHandle(handle);
    if (!rolledBack || readConfig(configFile).bytes != on || readJson(draft).object() != saved) return false;
    if (!cycle(QStringLiteral("EQ 꺼짐")) || readConfig(configFile).bytes.contains("Preamp:") ||
        !readJson(draft).object().value("liveConfig").toObject().value("devices").toObject().isEmpty()) return false;
    if (!cycle("1 / 2") || readConfig(configFile).bytes != on || readJson(draft).object() != saved) return false;
    const auto external = on + "# changed\n";
    if (!writeAtomicFile(configFile, external) || !cycle(blocked) || readConfig(configFile).bytes != external) return false;
    return writeJson(draft, document) && cycle(blocked) && readConfig(configFile).bytes == external;
}

static bool checkBindings()
{
    using namespace manager;
    constexpr CycleShortcut f13{CycleShortcut::Enabled | VK_F13};
    constexpr CycleShortcut chord{CycleShortcut::Enabled | ((MOD_CONTROL | MOD_SHIFT) << 8) | 'P'};
    static_assert(CycleShortcut{}.valid() && !CycleShortcut{}.enabled() && f13.enabled());
    static_assert(chord.valid() && chord.key() == 'P' && chord.modifiers() == (MOD_CONTROL | MOD_SHIFT));
    static_assert(!CycleShortcut{'A'}.valid() && !CycleShortcut{VK_SHIFT}.valid() &&
        !CycleShortcut{(MOD_CONTROL << 8) | VK_MENU}.valid() && !CycleShortcut{0xffffffff}.valid());
    static_assert(CycleShortcut{VK_NUMPAD5}.valid() && CycleShortcut{VK_F24}.valid() &&
        CycleShortcut{VK_ADD}.valid() && CycleShortcut{(MOD_SHIFT << 8) | '1'}.valid() &&
        CycleShortcut{(MOD_SHIFT << 8) | 'A'}.valid() && CycleShortcut{(MOD_SHIFT << 8) | VK_LEFT}.valid());
    constexpr CycleShortcut f12{CycleShortcut::Enabled | VK_F12};
    constexpr CycleShortcut shifted{f12.value | (MOD_SHIFT << 8)};
    static_assert(f12.valid() && shifted.valid());
    CyclePress press;
    if (!press.trigger(false, 0, f12) || press.trigger(false, 0, f12) ||
        press.trigger(true, 0, f12) || press.trigger(false, MOD_CONTROL, shifted) ||
        press.trigger(false, MOD_SHIFT, shifted) || press.trigger(true, MOD_SHIFT, shifted) ||
        !press.trigger(false, MOD_SHIFT, shifted) || press.trigger(true, 0, shifted) ||
        press.trigger(false, 0, CycleShortcut{VK_F12})) return false;

    CycleBinding binding{f13};
    unsigned saved = f13.value;
    int released = 0;
    auto reserve = [](int, CycleShortcut) { return true; };
    auto release = [&](int id) { released = id; };
    auto persist = [&](unsigned value) { saved = value; return true; };
    if (binding.change(f13, reserve, release, persist) != CycleOn) return false;
    const int old = binding.activeId;
    if (binding.change(chord, [](int, CycleShortcut) { return false; }, release, persist) != CycleConflict ||
        released || saved != f13.value || binding.activeId != old) return false;
    if (binding.change(chord, reserve, release, [](unsigned) { return false; }) != Unavailable ||
        !released || released == old || binding.activeId != old || binding.shortcut.value != f13.value) return false;
    if (binding.change(chord, reserve, release, persist) != CycleOn ||
        released != old || binding.activeId == old || saved != chord.value) return false;
    const CycleShortcut disabled{chord.value & ~CycleShortcut::Enabled};
    return binding.change(disabled, reserve, release, persist) == CycleOff &&
        saved == disabled.value && !binding.activeId && binding.shortcut.key() == 'P';
}


int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    const auto fontId = QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/malgun.ttf");
    if (fontId >= 0) app.setFont(QFont(QFontDatabase::applicationFontFamilies(fontId).value(0)));
    if (!checkBindings()) return 5;
    if (!checkCycle()) return 9;
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    ui::Window window(temp.path(), temp.filePath("missing.txt"), true);
    window.winId();
    QElapsedTimer elapsed;
    elapsed.start();
    window.activate("--cycle");
    auto* notice = window.findChild<QLabel*>();
    if (window.isVisible() || window.centralWidget() || !notice || !notice->isVisible() ||
        !notice->text().contains(QStringLiteral("프리셋 전환 보류")) ||
        !notice->testAttribute(Qt::WA_TranslucentBackground) || !notice->testAttribute(Qt::WA_ShowWithoutActivating) ||
        !notice->windowFlags().testFlag(Qt::WindowTransparentForInput) ||
        !notice->windowFlags().testFlag(Qt::WindowDoesNotAcceptFocus)) return 2;
    QImage pixels(notice->size(), QImage::Format_ARGB32_Premultiplied);
    pixels.fill(Qt::transparent);
    notice->render(&pixels);
    if (pixels.isNull()) return 6;
    for (int x : {0, pixels.width() - 1})
        for (int y : {0, pixels.height() - 1})
            if (pixels.pixelColor(x, y).alpha() != 0) return 7;
    if (pixels.pixelColor(pixels.width() / 2, pixels.height() / 2).alpha() < 240) return 8;
    QTimer::singleShot(400, &window, [&] { window.activate("--cycle"); });
    QTimer::singleShot(5000, &app, [] { QApplication::exit(3); });
    const int code = app.exec();
    if (code || elapsed.elapsed() < 1700 || notice->isVisible() ||
        window.findChildren<QLabel*>().size() != 1 || QFile::exists(temp.filePath("ui-drafts.json"))) return 4;
    return 0;
}
