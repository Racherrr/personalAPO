#include "PersonalUI/MainWindow.h"
#include "PersonalUI/InlineEditor.h"
#include "PersonalUI/Theme.h"
#include "Core/Config/ConfigImport.h"
#include "Core/Settings/SettingsStore.h"
#include <QApplication>
#include <QDialog>
#include <QClipboard>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>
#include <cstdio>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QLabel>
#include <QMouseEvent>
#include "Manager/CycleShortcut.h"
#include <QCheckBox>
#include <QKeyEvent>
#include <QListWidget>
#include <QKeySequence>
#include <QToolButton>
#include <QScrollArea>
#include <QStatusBar>
#include <QMessageBox>
#include <QScrollBar>
#include <QTabBar>
#include <QTemporaryDir>
#include <QInputDialog>
#include <windows.h>
#include <dwmapi.h>

using namespace Qt::StringLiterals;

// Link without ManagerClient.obj and redirect ApoConfig's production path lookup.
namespace ui
{
QString installedConfigPath() { return dataDirectory() + "/config.txt"; }
manager::UiReply requestManager(manager::UiRequest request)
{
    if (request == manager::ReadCycle) return manager::CycleOff;
    return request == manager::ReadMode ? manager::ModeOff : manager::Unavailable;
}
unsigned readCycleShortcut() { return VK_F13; }
unsigned savedKey{};
manager::UiReply setCycleShortcut(unsigned value)
{
    savedKey = value;
    const manager::CycleShortcut binding{value};
    if (!binding.valid()) return manager::Unavailable;
    return binding.enabled() ? manager::CycleOn : manager::CycleOff;
}
std::optional<manager::MigrationReply> requestMigration(QChar, const QString&, quintptr) { return {}; }
QString mockPlaying;
QString playingOutput(const ManagerSnapshot&) { return mockPlaying; }
bool defaultOutputMatches(const QString&) { return false; }
QString availableEndpoint(const ManagerSnapshot&, const QString&, bool) { return {}; }
bool changedEndpoint = false;
ManagerSnapshot readManager(const QString&)
{
    ManagerSnapshot state;
    state.ready = state.registrationReady = true;
    state.devices = {
        {"O:headphones", u"헤드폰 (USB DAC)"_s, u"연결 확인"_s, true},
        {"O:speakers", u"스피커 (Realtek Audio)"_s, u"연결 확인"_s},
        {"O:monitor", u"모니터 (HDMI Audio)"_s, u"연결 없음"_s},
        {"I:mic", u"마이크 (USB Audio)"_s, u"연결 확인"_s, true}
    };
    for (int i = 0; i < state.devices.size(); ++i)
        state.devices[i].guid = u"{10000000-0000-0000-0000-00000000000%1}"_s.arg(i);
    if (changedEndpoint) state.devices[0].name = "Updated";
    return state;
}
}

// Optional Windows-only readback. Keep synthetic dialogs off the user's screen.
class HiddenDialogs final : public QObject
{
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::Polish)
            if (auto* dialog = qobject_cast<QDialog*>(object)) dialog->setAttribute(Qt::WA_DontShowOnScreen);
        return false;
    }
};

static bool checkCaption(QDialog* dialog, bool dark)
{
    if (!dialog || !dialog->isVisible() || !dialog->testAttribute(Qt::WA_DontShowOnScreen)) return false;
    const auto hwnd = reinterpret_cast<HWND>(dialog->winId());
    // DWM supports readback of the dark-mode flag but not the explicit RGB attributes.
    BOOL immersive = FALSE;
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &immersive, sizeof(immersive)))) return false;
    std::printf("%s immersive=%d\n", qPrintable(dialog->objectName()), immersive);
    return bool(immersive) == dark;
}

int main(int argc, char** argv)
{
    QTemporaryDir temp;
    if (!temp.isValid() || !qputenv("LOCALAPPDATA", temp.path().toLocal8Bit()) ||
        ui::dataDirectory() != temp.path() + "/personalAPO" || !QDir().mkpath(ui::dataDirectory())) return 1;
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    const bool native = app.arguments().contains("--native-captions");
    if (app.platformName() != (native ? "windows" : "offscreen")) return 2;
    const auto fonts = qEnvironmentVariable("WINDIR") + "/Fonts/";
    for (const auto file : {"malgun.ttf", "malgunbd.ttf", "segoeui.ttf", "segoeuib.ttf"})
        QFontDatabase::addApplicationFont(fonts + file);
    ui::installEditorLabels();
    ui::installStyle();
    ui::setSystemFont();
    HiddenDialogs hide;
    if (native)
    {
        HIGHCONTRASTW contrast{sizeof(HIGHCONTRASTW)};
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
            (contrast.dwFlags & HCF_HIGHCONTRASTON)) return 28;
        app.installEventFilter(&hide);
    }
    for (const int size : {16, 18, 20, 23, 24, 27, 32, 36})
    {
        const auto image = ui::glyph(ui::Glyph::devices).pixmap(QSize(size, size), 1.).toImage();
        QRect bounds;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
                if (image.pixelColor(x, y).alpha() > 64) bounds |= QRect(x, y, 1, 1);
        if (bounds.isEmpty() || QRectF(bounds).center() != QRectF(image.rect()).center()) return 27;
    }
    QFile mock(ui::installedConfigPath());
    if (!mock.open(QIODevice::WriteOnly)) return 3;
    mock.close();
    auto nodes = ui::importNodes("Preamp: -4 dB\nFilter: ON PK Fc 100 Hz Gain 2 dB Q 1\n"
        "Filter: ON PK Fc 3200 Hz Gain -1.5 dB Q 1.5\nDelay: 2 ms\n");
    if (nodes.size() < 2) return 4;
    auto first = nodes.at(0).toObject();
    first["expanded"] = true;
    nodes[0] = first;
    auto eq = nodes.at(1).toObject();
    eq["expanded"] = true;
    nodes[1] = eq;
    const auto name = u"음악 감상"_s;
    const QJsonObject preset{{"nodes", nodes}, {"preset", name}, {"apps", QJsonObject{{"legacy", name}}}};
    const auto snapshot = temp.filePath("status.txt");
    const auto draft = ui::dataDirectory() + "/ui-drafts.json";
    const auto capture = [](QWidget& view, const QString& file) {
        const auto image = view.grab();
        return !image.isNull() && (!qEnvironmentVariableIsSet("PERSONALAPO_CAPTURE_LAYOUT") ||
            image.save(file + ".png"));
    };
    for (const QString theme : {u"Light"_s, u"Dark"_s})
    {
        if (!ui::writeJson(draft, {{"version", 1}, {"theme", theme}, {"bundlePresetsAdded", true},
            {"devices", QJsonObject{{"O:headphones", preset}}}, {"presets", QJsonObject{{name, preset}}}})) return 5;
        ui::Window editor(ui::dataDirectory(), snapshot);
        if (editor.findChild<QStatusBar*>()) return 28;
        if (native)
        {
            editor.setAttribute(Qt::WA_DontShowOnScreen);
            editor.show();
            DWM_WINDOW_CORNER_PREFERENCE corner{};
            if (FAILED(DwmGetWindowAttribute(reinterpret_cast<HWND>(editor.winId()), DWMWA_WINDOW_CORNER_PREFERENCE,
                    &corner, sizeof(corner))) || corner != DWMWCP_ROUND) return 38;
            const bool dark = theme == "Dark";
            auto* devices = editor.findChild<QPushButton*>("manageDevices");
            auto* cycle = editor.findChild<QToolButton*>("cycleAction");
            if (!devices || !cycle) return 21;
            for (auto* button : QList<QAbstractButton*>{devices, cycle})
            {
                bool checked = false;
                QTimer::singleShot(0, &editor, [&] {
                    auto* dialog = qobject_cast<QDialog*>(app.activeModalWidget());
                    checked = checkCaption(dialog, dark);
                    if (dialog) dialog->reject();
                });
                button->click();
                if (!checked) return 22;
            }
            editor.findChild<QToolButton*>("preferences")->click();
            auto* prefs = editor.findChild<QDialog*>("preferencesDialog");
            if (!checkCaption(prefs, dark)) return 23;
            prefs->reject();
            QInputDialog input(&editor);
            input.setObjectName("input");
            input.show();
            if (!checkCaption(&input, dark)) return 24;
            ui::applyTheme(editor, !dark);
            if (!checkCaption(&input, !dark)) return 25;
            continue;
        }
        editor.show();
        for (const auto size : {QSize(880, 560), QSize(1120, 700)})
        {
            editor.resize(size);
            app.processEvents();
            auto* nodes = editor.findChild<QScrollArea*>("nodeScroll");
            auto* cycle = editor.findChild<QToolButton*>("cycleAction");
            if (!capture(editor, "layout-" + theme + "-" + QString::number(size.width()))) return 6;
            if (nodes)
            {
                auto* bar = nodes->verticalScrollBar();
                const auto before = cycle ? cycle->mapTo(&editor, QPoint{}) : QPoint{};
                bar->setValue(bar->maximum());
                app.processEvents();
                if (!cycle || before != cycle->mapTo(&editor, QPoint{})) return 13;
                if (size.width() == 880 && !capture(editor, "controls-" + theme)) return 14;
                bar->setValue(0);
            }
            if (editor.size() != size || !nodes || !cycle || !cycle->isVisible() ||
                editor.findChild<QTabBar*>() || nodes->horizontalScrollBar()->maximum()) return 8;
        }
        if (theme == "Dark" && qEnvironmentVariableIsSet("PERSONALAPO_BENCH_UI"))
        {
            for (int batch = 0; batch < 5; ++batch)
            {
                QElapsedTimer timer;
                timer.start();
                for (int i = 0; i < 100; ++i)
                {
                    editor.onManagerChanged();
                    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                }
                std::printf("100 device refreshes %lld us\n", timer.nsecsElapsed() / 1000);
            }
        }
        auto* manage = editor.findChild<QPushButton*>("manageDevices");
        auto* power = editor.findChild<QToolButton*>("devicePower");
        if (!power || !capture(*power, "power-" + theme)) return 19;
        if (editor.findChild<QMessageBox*>()) return 29;
        // The fixture deliberately rejects writes to every endpoint.
        power->click();
        auto* alert = editor.findChild<QMessageBox*>("editorError");
        if (!alert || !alert->isVisible() || !alert->text().contains("GUID") ||
            editor.findChild<QStatusBar*>() || !capture(*alert, "error-" + theme)) return 30;
        alert->accept();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QPointer<QToolButton> originalButton(power);
        editor.onManagerChanged();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (!originalButton || originalButton != editor.findChild<QToolButton*>("devicePower")) return 20;
        if (!manage || !capture(*manage, "manage-" + theme)) return 17;
        ui::changedEndpoint = true;
        editor.onManagerChanged();
        if (editor.findChild<QLabel*>("deviceName")->text() != "Updated") return 26;
        ui::changedEndpoint = false;
        editor.onManagerChanged();
        bool inspected = false;
        QTimer::singleShot(0, &editor, [&] {
            auto* batch = qobject_cast<QDialog*>(app.activeModalWidget());
            if (!batch) return;
            inspected = batch->windowTitle() == u"장치 APO 관리"_s && capture(*batch, "batch-" + theme);
            auto* options = batch->findChild<QToolButton*>("installOptions");
            auto* buttons = batch->findChild<QDialogButtonBox*>();
            if (!options || !buttons || buttons->button(QDialogButtonBox::Ok)->isEnabled()) inspected = false;
            else
            {
                options->click();
                app.processEvents();
                inspected &= capture(*batch, "advanced-" + theme);
                auto* mode = batch->findChild<QComboBox*>();
                if (!mode || !mode->isVisible()) inspected = false;
                else
                {
                    mode->setCurrentIndex(1);
                    bool changeShown = false;
                    for (auto* label : batch->findChildren<QLabel*>())
                        if (label->text() == u"모드 변경 예정"_s) changeShown = true;
                    mode->setCurrentIndex(0);
                    inspected &= changeShown && !buttons->button(QDialogButtonBox::Ok)->isEnabled();
                }
            }
            batch->reject();
        });
        manage->click();
        if (!inspected) return 18;
        editor.activate("--cycle");
        auto* notice = editor.findChild<QLabel*>("cycleNotice");
        if (!notice || !capture(*notice, "notice-" + theme)) return 15;
        const auto image = notice->grab().toImage();
        if (image.pixelColor(8, image.height() / 2) != ui::editorPalette(theme == "Dark").color(QPalette::Base)) return 16;
        notice->hide();
        auto* prefs = editor.findChild<QToolButton*>("preferences");
        if (!prefs || prefs->shortcut() != QKeySequence(Qt::CTRL | Qt::Key_Comma)) return 11;
        editor.activate("--settings");
        app.processEvents();
        auto* dialog = editor.findChild<QDialog*>("preferencesDialog");
        if (!dialog || !dialog->isVisible() || !capture(*dialog, "settings-" + theme)) return 7;
        const auto* recovery = dialog->findChild<QComboBox*>("recoveryMode");
        if (!recovery || recovery->count() != 3 || recovery->currentIndex() != 0 ||
            !recovery->itemText(2).contains(u"부팅"_s) || !dialog->findChild<QPushButton*>("bootBenchmarkExport")) return 31;
        dialog->reject();
        prefs->click();
        app.processEvents();
        if (!dialog->isVisible() || editor.findChildren<QDialog*>("preferencesDialog").size() != 1) return 12;
        dialog->reject();
        app.processEvents();
        editor.activate("I:mic");
        if (editor.findChild<QToolButton*>("cycleAction")->isVisible()) return 9;
        editor.activate("O:headphones");
        if (!editor.findChild<QToolButton*>("cycleAction")->isVisible() ||
            ui::readJson(draft).object()["devices"].toObject()["O:headphones"].toObject() != preset) return 10;
        bool reordered = false;
        auto* cycleAction = editor.findChild<QToolButton*>("cycleAction");
        QTimer::singleShot(0, &editor, [&] {
            auto* popup = qobject_cast<QDialog*>(app.activeModalWidget());
            if (!popup) return;
            auto* choices = popup->findChild<QListWidget*>("cycleChoices");
            auto* key = popup->findChild<QPushButton*>("shortcutInput");
            auto* order = popup->findChild<QPushButton*>("presetOrderAction");
            auto* buttons = popup->findChild<QDialogButtonBox*>();
            if (!choices || choices->count() != 1 || !key || !order || order->isEnabled() || !buttons)
                return popup->reject();
            const auto press = [&](int qt, unsigned vk, Qt::KeyboardModifiers mods = {}) {
                QKeyEvent down(QEvent::KeyPress, qt, mods, 0, vk, 0);
                app.sendEvent(key, &down);
                QKeyEvent up(QEvent::KeyRelease, qt, mods, 0, vk, 0);
                app.sendEvent(key, &up);
            };
            key->click();
            press(Qt::Key_F12, VK_F12);
            if (key->text() != "F12" || key->isChecked()) return popup->reject();
            key->click();
            QKeyEvent shift(QEvent::KeyPress, Qt::Key_Shift, Qt::NoModifier, 0, VK_SHIFT, 0);
            app.sendEvent(key, &shift);
            if (!key->text().startsWith("Shift +")) return popup->reject();
            press(Qt::Key_A, 'A', Qt::ShiftModifier);
            if (key->text() != "Shift + A") return popup->reject();
            key->click();
            press(Qt::Key_Exclam, '1', Qt::ShiftModifier);
            if (key->text() != "Shift + 1") return popup->reject();
            key->click();
            press(Qt::Key_Plus, VK_ADD, Qt::KeypadModifier);
            if (key->text() != "Num +") return popup->reject();
            key->click();
            press(Qt::Key_A, 'A');
            if (!key->isChecked()) return popup->reject();
            press(Qt::Key_Escape, VK_ESCAPE);
            if (key->isChecked() || key->text() != "Num +" || !popup->isVisible()) return popup->reject();
            key->click();
            QKeyEvent chord(QEvent::KeyPress, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier, 0, 'P', 0);
            app.sendEvent(key, &chord);
            if (key->text() != "Ctrl + Shift + P") return popup->reject();
            choices->item(0)->setCheckState(Qt::Checked);
            if (!order->isEnabled() || !capture(*popup, "shortcut-" + theme)) return popup->reject();
            QTimer::singleShot(0, popup, [&] {
                auto* side = qobject_cast<QDialog*>(app.activeModalWidget());
                if (!side || side == popup) return;
                auto* steps = side->findChild<QListWidget*>("cycleSteps");
                auto* up = side->findChild<QPushButton*>("cycleUp");
                if (!steps || steps->count() != 2 || !up) return side->reject();
                steps->setCurrentRow(1);
                up->click();
                reordered = steps->item(0)->data(Qt::UserRole).toString().isEmpty() &&
                    !(steps->item(0)->flags() & Qt::ItemIsUserCheckable) && capture(*side, "cycle-" + theme);
                side->accept();
            });
            order->click();
            buttons->button(QDialogButtonBox::Save)->click();
        });
        cycleAction->click();
        const auto savedSteps = ui::readJson(draft).object()["devices"].toObject()["O:headphones"].toObject()["cycle"].toArray();
        if (!reordered || savedSteps != QJsonArray{QJsonValue::Null, name} ||
            ui::savedKey != ('P' | ((MOD_CONTROL | MOD_SHIFT) << 8))) return 31;
        QTimer::singleShot(0, &editor, [&] {
            auto* popup = qobject_cast<QDialog*>(app.activeModalWidget());
            if (!popup) return;
            auto* key = popup->findChild<QPushButton*>("shortcutInput");
            auto* enabled = popup->findChild<QCheckBox*>();
            auto* buttons = popup->findChild<QDialogButtonBox*>();
            if (!key || !buttons || !enabled) return popup->reject();
            enabled->setChecked(true);
            key->click();
            QKeyEvent chord(QEvent::KeyPress, Qt::Key_F12, Qt::ShiftModifier, 0, VK_F12, 0);
            app.sendEvent(key, &chord);
            if (key->text() != "Shift + F12") return popup->reject();
            buttons->button(QDialogButtonBox::Save)->click();
        });
        cycleAction->click();
        if (ui::savedKey != (manager::CycleShortcut::Enabled | (MOD_SHIFT << 8) | VK_F12)) return 40;
        const auto beforeCancel = ui::readJson(draft).object();
        bool restored = false;
        QTimer::singleShot(0, &editor, [&] {
            auto* popup = qobject_cast<QDialog*>(app.activeModalWidget());
            if (!popup) return;
            auto* steps = popup->findChild<QListWidget*>("cycleChoices");
            if (steps && steps->count() == 1)
            {
                restored = steps->item(0)->checkState() == Qt::Checked;
                steps->item(0)->setCheckState(Qt::Unchecked);
            }
            popup->reject();
        });
        cycleAction->click();
        if (!restored || ui::readJson(draft).object() != beforeCancel) return 39;

        auto* studio = editor.findChild<QPushButton*>("openStudio");
        auto* preferences = editor.findChild<QToolButton*>("preferences");
        if (!studio || !preferences) return 32;
        auto* header = preferences->parentWidget();
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            studio->click();
            app.processEvents();
            QPointer<QMainWindow> view = editor.findChild<QMainWindow*>();
            if (!view || !view->isVisible() || !header->isEnabled() || !view->close()) return 33;
            app.sendPostedEvents(nullptr, QEvent::DeferredDelete);
            app.processEvents();
            if (view || !editor.isEnabled() || !studio->isEnabled() || !preferences->isEnabled() ||
                app.activeModalWidget()) return 34;
            for (bool maximized : {true, false})
            {
                // On a small logical desktop the midpoint can land on Settings after maximizing.
                const auto* brand = header->findChild<QLabel*>("brand");
                if (!brand || !brand->isVisible()) return 36;
                const auto pos = brand->mapTo(header, brand->rect().center());
                QMouseEvent event(QEvent::MouseButtonDblClick, pos, header->mapToGlobal(pos),
                    Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                app.sendEvent(header, &event);
                app.processEvents();
                if (editor.isMaximized() != maximized) return 35;
            }
        }
    }
    if (!native)
    {
        ui::mockPlaying = "O:speakers";
        const QJsonObject entry{{"nodes", nodes}, {"preset", "A"}, {"cycle", QJsonArray{"A", "B"}}};
        if (!ui::writeJson(draft, {{"version", 1}, {"bundlePresetsAdded", true},
            {"devices", QJsonObject{{"O:speakers", entry}}}, {"presets", QJsonObject{{"A", entry}, {"B", entry}}}})) return 41;
        ui::Window editor(ui::dataDirectory(), snapshot);
        editor.show();
        app.processEvents();
        auto* picker = editor.findChild<QComboBox*>("presetPicker");
        if (!picker || picker->currentText() != "A" || picker->count() != 3) return 42;
        picker->showPopup();
        app.processEvents();
        auto* view = picker->view();
        const auto start = view->visualRect(picker->model()->index(0, 0)).center();
        const auto end = view->visualRect(picker->model()->index(1, 0)).bottomLeft() + QPoint(15, -2);
        const auto send = [&](QEvent::Type type, QPoint pos, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent e(type, pos, view->viewport()->mapToGlobal(pos), button, buttons, Qt::NoModifier);
            app.sendEvent(view->viewport(), &e);
        };
        send(QEvent::MouseButtonPress, start, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseMove, end, Qt::NoButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, end, Qt::LeftButton, Qt::NoButton);
        app.processEvents();
        const auto saved = [&] { return ui::readJson(draft).object()["devices"].toObject()["O:speakers"].toObject(); };
        if (picker->itemText(0) != "B" || picker->currentText() != "A" || saved()["cycle"] != entry["cycle"] ||
            saved()["presetOrder"].toArray() != QJsonArray{"B", "A"}) return 43;
        app.clipboard()->setText("Preamp: -4 dB\nFilter: ON LS Fc 90 Hz Gain 2 dB Q 0.70");
        picker->setFocus();
        for (int key : {Qt::Key_V, Qt::Key_Z})
        {
            QKeyEvent event(QEvent::KeyPress, key, Qt::ControlModifier);
            app.sendEvent(&editor, &event);
            if (saved()["nodes"].toArray().size() != nodes.size() + (key == Qt::Key_V ? 2 : 0)) return 44;
        }
    }
    return 0;
}
