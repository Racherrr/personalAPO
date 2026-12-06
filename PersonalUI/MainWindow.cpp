#include "MainWindow.h"
#include "SettingsStore.h"
#include "EditorLabels.h"
#include "Theme.h"
#include "Programs.h"
#include "ConfigImport.h"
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
#include <QScreen>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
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
Window::Window(const QString& directory, const QString& snapshot)
    : documentPath_(directory + "/ui-drafts.json"), snapshotPath_(snapshot)
{
    auto initial = readJson(documentPath_);
    writable_ = !ui::hasMigrationJournal(directory) &&
        (!QFile::exists(documentPath_) || (initial.isObject() && initial.object().value("version").toInt() == 1));
    data_ = initial.object();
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
    header->setFixedHeight(40);
    header->setObjectName("surface");
    auto* nav = new QHBoxLayout(header);
    nav->setContentsMargins(14, 0, 0, 0);
    nav->setSpacing(12);
    nav->addWidget(heading("personalAPO"));
    pages_ = new QStackedWidget;
    auto* tabs = new QTabBar;
    tabs->setAccessibleName(u"페이지 이동"_s);
    tabs->setDrawBase(false);
    tabs->setFocusPolicy(Qt::StrongFocus);
    tabs->setExpanding(false);
    for (const auto& title : {u"장치 설정"_s, u"프로그램 설정"_s, u"환경 설정"_s}) tabs->addTab(title);
    nav->addWidget(tabs);
    nav->addStretch();
#ifdef Q_OS_WIN
    caption_ = header;
    const auto captionButton = [this](ui::Glyph icon, const QString& label, auto action) {
        auto* button = new QToolButton;
        button->setProperty("captionButton", true);
        button->setFixedSize(44, 40);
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
    body->addWidget(pages_, 1);
    connect(tabs, &QTabBar::currentChanged, pages_, &QStackedWidget::setCurrentIndex);
    connect(pages_, &QStackedWidget::currentChanged, tabs, &QTabBar::setCurrentIndex);

    createDevicesPage();
    programs_ = new ui::Programs(data_, [this] { save(); });
    pages_->addWidget(programs_);
    programs_->refresh();
    createSettingsPage();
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
    statusBar()->setSizeGripEnabled(false);
    dark_ = data_.value("theme").toString() == "Dark";
    theme_->setCurrentIndex(dark_ ? 1 : 0);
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
    rebuildPresets();
    if (!writable_ && !ui::hasMigrationJournal(directory)) QMessageBox::warning(this, "personalAPO", u"초안 저장 파일을 읽을 수 없어 덮어쓰기를 차단했습니다."_s);
}

void Window::onManagerChanged()
{
    if (QApplication::activeModalWidget()) pendingRefresh_ = true;
    else refreshDevices();
}

void Window::closeForExit()
{
    live_.closeAfterApply = true;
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
int Window::captionHit(const MSG& event) const
{
    if (!caption_ || isFullScreen()) return HTCLIENT;
    POINT point{static_cast<short>(LOWORD(event.lParam)), static_cast<short>(HIWORD(event.lParam))};
    RECT bounds{};
    GetWindowRect(event.hwnd, &bounds);
    if (!IsZoomed(event.hwnd))
    {
        const auto dpi = GetDpiForWindow(event.hwnd);
        const int padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        const int x = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + padding;
        const int y = GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + padding;
        const bool left = point.x < bounds.left + x, right = point.x >= bounds.right - x;
        if (point.y < bounds.top + y) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
        if (point.y >= bounds.bottom - y) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
    }
    ScreenToClient(event.hwnd, &point);
    const auto dpr = devicePixelRatioF();
    const QPoint local(qFloor(point.x / dpr), qFloor(point.y / dpr));
    if (maximize_ && maximize_->rect().contains(maximize_->mapFrom(this, local))) return HTMAXBUTTON;
    const auto at = caption_->mapFrom(this, local);
    if (!caption_->rect().contains(at)) return HTCLIENT;
    for (auto* child = caption_->childAt(at); child && child != caption_; child = child->parentWidget())
        if (qobject_cast<QTabBar*>(child) || qobject_cast<QAbstractButton*>(child)) return HTCLIENT;
    return HTCAPTION;
}
#endif

#ifdef Q_OS_WIN
bool Window::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
    const auto* event = static_cast<const MSG*>(message);
    if (caption_ && event->message == WM_NCCALCSIZE && event->wParam)
    {
        auto& area = reinterpret_cast<NCCALCSIZE_PARAMS*>(event->lParam)->rgrc[0];
        if (IsZoomed(event->hwnd))
        {
            MONITORINFO info{sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromWindow(event->hwnd, MONITOR_DEFAULTTONEAREST), &info))
                area = info.rcWork;
        }
        *result = 0;
        return true;
    }
    if (caption_ && event->message == WM_NCACTIVATE)
    {
        *result = DefWindowProcW(event->hwnd, event->message, event->wParam, -1);
        return true;
    }
    if (caption_ && event->message == WM_NCHITTEST)
    {
        *result = captionHit(*event);
        return true;
    }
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
    if (QApplication::activeModalWidget()) return;
    if (request == "--settings") pages_->setCurrentIndex(2);
    else if (request.startsWith("O:") || request.startsWith("I:"))
    {
        pages_->setCurrentIndex(0);
        preferred_ = request;
        refreshDevices();
    }
    if (isMinimized()) showNormal();
    else show();
    raise();
    activateWindow();
    if (ui::hasMigrationJournal(QFileInfo(documentPath_).absolutePath()) && !restoreMigration()) return;
    if (request == "--migration") migrateEndpoint();
}

bool Window::eventFilter(QObject* watched, QEvent* event)
{
    const auto* widget = qobject_cast<QWidget*>(watched);
    if (!widget || widget->window() != this) return QMainWindow::eventFilter(watched, event);
    if (event->type() == QEvent::KeyPress && pages_ && pages_->currentIndex() == 0 &&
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
                if (clipboard && clipboard->hasFormat("application/x-personalapo-node"))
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
