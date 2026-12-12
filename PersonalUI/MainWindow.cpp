#include "MainWindow.h"
#include "AuditionJournal.h"
#include "Core/Config/ApoConfig.h"
#ifdef Q_OS_WIN
#include "../Manager/DevLifecycleLock.h"
#endif
#include "IntegratedCaption.h"
#include "Core/Settings/SettingsStore.h"
#include "EditorLabels.h"
#include "Theme.h"
#include "Core/Config/ConfigImport.h"
#include "MigrationTransaction.h"
#include <QApplication>
#include <QMimeData>
#include <QClipboard>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QCloseEvent>
#include <QEvent>
#include <QFileInfo>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QWindow>
#include <QScreen>
#include <QDialog>
#include <QToolButton>
#include <QVBoxLayout>
#include <QComboBox>
#include <QtMath>
#ifdef Q_OS_WIN
#include <windows.h>
#endif
#include <QIcon>
#include <QPushButton>

using namespace Qt::StringLiterals;

namespace ui
{
Window::Window(const QString& directory, const QString& snapshot, bool background)
    : documentPath_(directory + "/ui-drafts.json"), snapshotPath_(snapshot)
{
    cycleTimer_.setSingleShot(true);
    connect(&cycleTimer_, &QTimer::timeout, this, [this] {
        hideCycleNotice();
        if (!workspace_ && !initializing_) QApplication::quit();
    });
    if (!background) initializeEditor();
}

void Window::initializeEditor()
{
    initializing_ = true;
    const auto directory = QFileInfo(documentPath_).absolutePath();
    auto initial = readJson(documentPath_);
    writable_ = !ui::hasMigrationJournal(directory) &&
        (!QFile::exists(documentPath_) || (initial.isObject() && initial.object().value("version").toInt() == 1));
    data_ = initial.object();
    QString auditionRecoveryError;
    const auto auditionRecord = directory + "/eq-audition.json";
    if (AuditionJournal::exists(auditionRecord))
    {
#ifdef Q_OS_WIN
        manager::DevLifecycleLock operation;
        if (!operation) auditionRecoveryError = u"다른 작업이 진행 중이라 이전 EQ 스튜디오를 복원하지 못했습니다."_s;
        else
#endif
        if (writable_) auditionRecoveryError = AuditionJournal::recover(auditionRecord, installedConfigPath(), backupDirectory(), data_);
        else auditionRecoveryError = u"초안 또는 장치 이전 기록을 확인할 수 없어 이전 EQ 스튜디오 복원을 중단했습니다."_s;
        configurationRecoveryBlocked_ = AuditionJournal::exists(auditionRecord);
        writable_ &= !configurationRecoveryBlocked_;
    }
    if (writable_ && ui::migrateLegacyVst(data_)) save();
    const bool seedDeviceDefaults = writable_ && !QFile::exists(documentPath_);
    if (writable_ && !data_.value("bundlePresetsAdded").toBool())
    {
        auto all = data_.value("presets").toObject();
        const auto builtin = ui::builtinPresets();
        for (auto preset = builtin.begin(); preset != builtin.end(); ++preset)
            if (!all.contains(preset.key())) all.insert(preset.key(), preset.value());
        data_["presets"] = all;
        data_["bundlePresetsAdded"] = true;
        data_["bundleMapPending"] = seedDeviceDefaults;
        save();
    }
    loadAliases();
    setWindowTitle("personalAPO");
    setMinimumSize(880, 560);
    if (!restoreGeometry(QByteArray::fromBase64(data_.value("geometry").toString().toLatin1())))
    {
        // Sidebar, scroll bar and margins leave room for the channel matrix.
        const auto available = screen()->availableGeometry().size();
        resize(QSize(1120, 700).boundedTo(available));
    }


    auto* central = new QWidget;
    auto* body = new QVBoxLayout(central);
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    auto* header = new QWidget;
    header->setFixedHeight(44);
    header->setObjectName("surface");
    auto* nav = new QHBoxLayout(header);
    nav->setContentsMargins(16, 0, 0, 0);
    auto* mark = new QLabel;
    mark->setPixmap(QIcon(":/theme/app.png").pixmap(QSize(26, 26), devicePixelRatioF()));
    nav->addWidget(mark);
    nav->setSpacing(9);
    auto* brand = new QLabel("personalAPO");
    brand->setObjectName("brand");
    nav->addWidget(brand);
    nav->addStretch();
    settingsButton_ = new QToolButton;
    settingsButton_->setObjectName("preferences");
    settingsButton_->setIcon(glyph(Glyph::settings));
    settingsButton_->setIconSize(glyphSize(Glyph::settings, settingsButton_->font()));
    settingsButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    settingsButton_->setText(u"설정"_s);
    settingsButton_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));
    settingsButton_->setToolTip(u"환경 설정 (Ctrl+,)"_s);
    settingsButton_->setFocusPolicy(Qt::StrongFocus);
    connect(settingsButton_, &QToolButton::clicked, this, &Window::openSettings);
    nav->addWidget(settingsButton_);
#ifdef Q_OS_WIN
    caption_ = header;
    const auto captionButton = [this](ui::Glyph icon, const QString& label, auto action) {
        auto* button = new QToolButton;
        button->setProperty("captionButton", true);
        button->setFixedSize(46, 44);
        button->setIcon(ui::glyph(icon));
        button->setIconSize(QSize(16, 16));
        button->setFocusPolicy(Qt::StrongFocus);
        button->setToolTip(label);
        button->setAccessibleName(label);
        connect(button, &QToolButton::clicked, this, action);
        return button;
    };
    // Keep the native window styles for the system menu, resize, and Snap.
    auto* controls = new QWidget;
    auto* buttons = new QHBoxLayout(controls);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(0);
    auto* minimize = captionButton(ui::Glyph::minimize, u"최소화"_s, [this] { showMinimized(); });
    maximize_ = captionButton(ui::Glyph::maximize, u"최대화"_s, [this] { toggleMaximize(); });
    auto* closeButton = captionButton(ui::Glyph::close, u"닫기"_s, [this] { this->close(); });
    closeButton->setObjectName("captionClose");
    buttons->addWidget(minimize);
    buttons->addWidget(maximize_);
    buttons->addWidget(closeButton);
    nav->addWidget(controls);
#endif
    body->addWidget(header);
    createDevicesPage();
    body->addWidget(workspace_, 1);
    qApp->installEventFilter(this);
    live_.backupIdle.setSingleShot(true);
    live_.backupIdle.setInterval(1000);
    connect(&live_.backupIdle, &QTimer::timeout, this, [this] {
        if (history_.gestureActive() && QApplication::mouseButtons().testFlag(Qt::LeftButton)) return;
        ++live_.backupGeneration;
        live_.backedGeneration.reset();
    });
    live_.applyTimer.setSingleShot(true);
    live_.applyTimer.setInterval(0);
    connect(&live_.applyTimer, &QTimer::timeout, this, [this] { applyPending(); });
    setCentralWidget(central);
#ifdef Q_OS_WIN
    SetWindowPos(reinterpret_cast<HWND>(winId()), nullptr, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    updateMaximizeButton();
#endif
    dark_ = data_.value("theme").toString() == "Dark";
    applyEditorTheme();
    watcher_.addPath(QFileInfo(snapshotPath_).absolutePath());
    if (QFile::exists(snapshotPath_)) watcher_.addPath(snapshotPath_);
    const auto onSnapshot = [this] {
        if (QApplication::activeModalWidget()) pendingRefresh_ = true;
        else refreshDevices();
    };
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, onSnapshot);
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, onSnapshot);
    connect(qApp, &QApplication::focusChanged, this, [this] {
        if (pendingRefresh_ || !live_.pendingApplies.isEmpty() || live_.closeAfterApply)
            QTimer::singleShot(0, this, [this] {
                if (!QApplication::activeModalWidget())
                {
                    if (pendingRefresh_) refreshDevices();
                    if (!live_.pendingApplies.isEmpty()) live_.applyTimer.start();
                    else if (live_.closeAfterApply && !live_.applyInFlight) this->close();
                }
            });
    });
    refreshDevices();
    rebuildDevicePresets();
    if (!auditionRecoveryError.isEmpty()) QMessageBox::warning(this, u"EQ 스튜디오 복원"_s, auditionRecoveryError);
    else if (!writable_ && !ui::hasMigrationJournal(directory)) QMessageBox::warning(this, "personalAPO", u"초안 저장 파일을 읽을 수 없어 덮어쓰기를 차단했습니다."_s);
    initializing_ = false;
}

void Window::onManagerChanged()
{
    if (QApplication::activeModalWidget()) pendingRefresh_ = true;
    else refreshDevices();
}

void Window::closeForExit()
{
    if (!workspace_) { QApplication::quit(); return; }
    live_.closeAfterApply = true;
    if (settingsDialog_ && QApplication::activeModalWidget() == settingsDialog_) settingsDialog_->reject();
    if (!QApplication::activeModalWidget()) close();
}

#ifdef Q_OS_WIN
void Window::toggleMaximize()
{
    if (isMaximized()) showNormal();
    else showMaximized();
}
#endif

#ifdef Q_OS_WIN
void Window::updateMaximizeButton()
{
    if (!maximize_) return;
    const auto label = isMaximized() ? u"복원"_s : u"최대화"_s;
    maximize_->setIcon(ui::glyph(isMaximized() ? ui::Glyph::restore : ui::Glyph::maximize));
    maximize_->setToolTip(label);
    maximize_->setAccessibleName(label);
}
#endif

#ifdef Q_OS_WIN
void Window::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) updateMaximizeButton();
}
#endif

#ifdef Q_OS_WIN
bool Window::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
    const auto* event = static_cast<const MSG*>(message);
    if (integratedCaptionEvent(*this, caption_, maximize_, *event, result, true)) return true;
    if (caption_ && event->message == WM_NCLBUTTONDOWN && event->wParam == HTMAXBUTTON)
    {
        // Leave non-client hover to Windows for Snap Layouts.
        *result = 0;
        return true;
    }
    if (caption_ && event->message == WM_NCLBUTTONUP && event->wParam == HTMAXBUTTON)
    {
        toggleMaximize();
        *result = 0;
        return true;
    }
    if (event->message == WM_COPYDATA &&
        reinterpret_cast<HWND>(event->wParam) == FindWindowW(manager::ManagerWindowClass, nullptr))
    {
        const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(event->lParam);
        if (!data || data->dwData != manager::EditorCommand || !data->lpData ||
            data->cbData < sizeof(wchar_t) || data->cbData > 8192 || data->cbData % sizeof(wchar_t)) return false;
        const auto* text = static_cast<const wchar_t*>(data->lpData);
        const auto size = data->cbData / sizeof(wchar_t) - 1;
        if (text[size]) return false;
        const auto command = QString::fromWCharArray(text, size);
        QTimer::singleShot(0, this, [this, command] {
            if (command == "--quit")
            {
                managerRequestedExit_ = true;
                closeForExit();
            }
            else if (!managerRequestedExit_) activate(command);
        });
        *result = 1;
        return true;
    }
    return QMainWindow::nativeEvent(eventType, message, result);
}
#endif

#ifdef Q_OS_WIN
bool Window::managerRequestedExit() const { return managerRequestedExit_; }
#endif

void Window::activate(const QString& request)
{
    if (initializing_) return;
    if (request == "--cycle") { cyclePreset(); return; }
    if (auto* modal = QApplication::activeModalWidget())
    {
        if (modal == settingsDialog_) { modal->raise(); modal->activateWindow(); }
        return;
    }
    if (!workspace_) initializeEditor();
    if (request.startsWith("O:") || request.startsWith("I:"))
    {
        preferred_ = request;
        refreshDevices();
    }
    if (isMinimized()) showNormal();
    else show();
    raise();
    activateWindow();
    if (ui::hasMigrationJournal(QFileInfo(documentPath_).absolutePath()) && !restoreMigration()) return;
    if (request == "--migration") migrateEndpoint();
    else if (request == "--settings") openSettings();
}

bool Window::eventFilter(QObject* watched, QEvent* event)
{
    const auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || widget->window() != this) return QMainWindow::eventFilter(watched, event);
#ifdef Q_OS_WIN
    // Use the Qt client-side press to start a native system move. This does not
    // depend on a preceding non-client mouse sequence from the owned studio.
    if (caption_ && (widget == caption_ || caption_->isAncestorOf(widget)) &&
        (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick))
    {
        auto* mouse = static_cast<QMouseEvent*>(event);
        const auto at = caption_->mapFromGlobal(mouse->globalPosition().toPoint());
        if (captionDragArea(caption_, at))
        {
            if (mouse->button() == Qt::LeftButton)
            {
                if (event->type() == QEvent::MouseButtonDblClick) toggleMaximize();
                else if (windowHandle() && !windowHandle()->startSystemMove())
                {
                    ReleaseCapture();
                    SendMessageW(reinterpret_cast<HWND>(winId()), WM_SYSCOMMAND, SC_MOVE | HTCAPTION, 0);
                }
                return true;
            }
            if (mouse->button() == Qt::RightButton && event->type() == QEvent::MouseButtonPress)
            {
                POINT screenPoint{};
                GetCursorPos(&screenPoint);
                SendMessageW(reinterpret_cast<HWND>(winId()), WM_SYSCOMMAND, SC_MOUSEMENU,
                    MAKELPARAM(screenPoint.x, screenPoint.y));
                return true;
            }
        }
    }
#endif
    if (event->type() == QEvent::KeyPress && !comparisonOwnsConfig_ && workspace_ &&
        !key_.isEmpty() && !QApplication::activeModalWidget())
    {
        const auto* key = static_cast<QKeyEvent*>(event);
        bool textEditor = false;
        for (auto* focus = QApplication::focusWidget(); focus && focus != this; focus = focus->parentWidget())
            if (qobject_cast<QLineEdit*>(focus) || qobject_cast<QAbstractSpinBox*>(focus) ||
                qobject_cast<QTextEdit*>(focus) || qobject_cast<QPlainTextEdit*>(focus))
                textEditor = true;
        if (!textEditor)
        {
            const bool control = key->modifiers() == Qt::ControlModifier;
            const bool redo = (control && key->key() == Qt::Key_Y) ||
                (key->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) && key->key() == Qt::Key_Z);
            if (redo) { step(true); return true; }
            if (control && key->key() == Qt::Key_Z) { step(false); return true; }
            if (control && key->key() == Qt::Key_V)
            {
                const auto* clipboard = QApplication::clipboard()->mimeData();
                if (clipboard && (clipboard->hasFormat("application/x-personalapo-node") || clipboard->hasText()))
                {
                    pasteNode();
                    return true;
                }
            }
        }
    }
    if (event->type() == QEvent::MouseButtonPress) history_.endGesture();
    else if (event->type() == QEvent::MouseButtonRelease && history_.gestureActive()) live_.backupIdle.start();
    return QMainWindow::eventFilter(watched, event);
}

void Window::closeEvent(QCloseEvent* event)
{
    if (!workspace_) { event->accept(); return; }
    if (!live_.closeAfterApply && data_.value("confirmClose").toBool() &&
        QMessageBox::question(this, "personalAPO", u"편집 창을 닫을까요? Manager는 계속 실행됩니다."_s) != QMessageBox::Yes)
        event->ignore();
    else
    {
        finishComment();
        applyPending();
        if (live_.applyInFlight || !live_.pendingApplies.isEmpty())
        {
            live_.closeAfterApply = true;
            event->ignore();
            return;
        }
        if (!closeComparison()) { live_.closeAfterApply = false; event->ignore(); return; }
        data_["geometry"] = QString::fromLatin1(saveGeometry().toBase64());
        if (writable_) save();
        event->accept();
    }
}

bool Window::save()
{
    data_["version"] = 1;
    if (writable_ && writeJson(documentPath_, data_)) return true;
    QMessageBox::warning(this, "personalAPO", u"초안 저장에 실패했습니다."_s);
    return false;
}
}
