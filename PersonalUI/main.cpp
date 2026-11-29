#include "ResponsePlot.h"
#include "ApoConfig.h"
#include "Theme.h"
#include "Programs.h"
#include "NodeHelp.h"
#include "InlineEditor.h"
#include "ConfigImport.h"
#include "TrustedVst.h"
#include "HelpButton.h"
#include "Manager/UiMessage.h"
#ifdef PERSONAL_APO_INTEGRATED
#include "Manager/Integrated.h"
#include <mutex>
#include <objbase.h>
#endif

#include <QApplication>
#include <QFutureWatcher>
#include <QPromise>
#include <QThreadPool>
#include <QRegularExpression>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCloseEvent>
#include <QSettings>
#include <QSet>
#include <QHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLockFile>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPainter>
#include <QPushButton>
#include <QPointer>
#include <QSaveFile>
#include <QScrollArea>
#include <QTableWidget>
#include <QHeaderView>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QFileSystemWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStringDecoder>
#include <windows.h>
#ifdef Q_OS_WIN
#include <shellapi.h>
#include <QWinEventNotifier>
#endif
#include <functional>
#include <optional>
#include <utility>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
const QStringList kinds{u"프리앰프"_s, u"파라메트릭 EQ"_s, u"그래픽 EQ"_s, u"개별 필터"_s,
    u"채널 선택"_s, u"채널 복사 및 믹싱"_s, u"시간 지연"_s, u"임펄스 응답 (컨볼루션)"_s, u"VST 플러그인"_s,
    u"Include"_s, u"주석"_s, u"사용자 정의 APO 명령어"_s};

QString dataDirectory()
{
    return qEnvironmentVariable("LOCALAPPDATA") + "/personalAPO";
}

bool writeJson(const QString& path, const QJsonObject& data)
{
    QSaveFile file(path);
    const auto bytes = QJsonDocument(data).toJson();
    return bytes.size() <= 16 * 1024 * 1024 && file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

QJsonDocument readJson(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) return {};
    return QJsonDocument::fromJson(file.readAll());
}

struct Endpoint
{
    QString key, name, slot;
    bool isDefault{}, target{};
    QString guid{};
    bool operator==(const Endpoint& other) const
    {
        return key == other.key && name == other.name && slot == other.slot && guid == other.guid &&
            isDefault == other.isDefault && target == other.target;
    }
};

struct ManagerSnapshot
{
    QVector<Endpoint> devices;
    QString status;
    bool ready{};
    bool registrationReady{};
    bool deviceReadIncomplete{};
};

#ifdef PERSONAL_APO_INTEGRATED
std::mutex managerSnapshotLock;
ManagerSnapshot managerSnapshot;

QString startupCommand()
{
    return '"' + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --background";
}

constexpr auto startupRegistry = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto startupKey = "personalAPO";
constexpr auto legacyStartupKey = "personalAPO Manager";

void migrateStartup()
{
    QSettings settings(startupRegistry, QSettings::NativeFormat);
    if (!settings.contains(legacyStartupKey) && !settings.contains(startupKey)) return;
    settings.setValue(startupKey, startupCommand());
    settings.sync();
    if (settings.status() == QSettings::NoError && settings.contains(startupKey))
    {
        settings.remove(legacyStartupKey);
        settings.sync();
    }
}
#endif

manager::UiReply requestManager(manager::UiRequest request)
{
#ifdef PERSONAL_APO_INTEGRATED
    return manager::requestIntegrated(request);
#elif defined(Q_OS_WIN)
    const auto target = FindWindowW(L"personalAPO.Manager.Window", nullptr);
    static const auto message = RegisterWindowMessageW(manager::UiMessageName);
    DWORD_PTR reply{};
    if (target && message && SendMessageTimeoutW(target, message, request, 0,
        SMTO_ABORTIFHUNG | SMTO_BLOCK, 700, &reply))
        return static_cast<manager::UiReply>(reply);
#else
    Q_UNUSED(request);
#endif
    return manager::Unavailable;
}

ManagerSnapshot readManager(const QString& path)
{
#ifdef PERSONAL_APO_INTEGRATED
    Q_UNUSED(path);
    const std::lock_guard lock(managerSnapshotLock);
    return managerSnapshot;
#else
    ManagerSnapshot state;
    if (!FindWindowW(L"personalAPO.Manager.Window", nullptr)) return state;
    QByteArray bytes;
#ifdef Q_OS_WIN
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
        else if (line == "R\t1") state.registrationReady = true;
        else if (line.startsWith("S\t")) state.status += line.mid(2) + '\n';
    }
    state.ready = true;
    return state;
#endif
}

class DragHandle : public QLabel
{
public:
    DragHandle(int row, QWidget* source) : QLabel(source), row_(row), source_(source)
    {
        setFixedSize(24, 24);
        setAlignment(Qt::AlignCenter);
        setCursor(Qt::OpenHandCursor);
        setToolTip(u"끌어서 처리 순서 변경"_s);
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        ui::glyph(ui::Glyph::grip).paint(&painter, rect().adjusted(3, 3, -3, -3));
    }
    void mousePressEvent(QMouseEvent* event) override { start_ = event->position().toPoint(); }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!(event->buttons() & Qt::LeftButton) ||
            (event->position().toPoint() - start_).manhattanLength() < QApplication::startDragDistance()) return;
        QDrag drag(source_);
        auto* mime = new QMimeData;
        mime->setData("application/x-personalapo-row", QByteArray::number(row_));
        drag.setMimeData(mime);
        drag.exec(Qt::MoveAction);
    }
private:
    int row_;
    QWidget* source_;
    QPoint start_;
};

class NodePanel : public QWidget
{
public:
    NodePanel() { setAcceptDrops(true); }
    std::function<void(int, int)> moved;
protected:
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (event->source() == this && event->mimeData()->hasFormat("application/x-personalapo-row"))
            event->acceptProposedAction();
    }
    void dropEvent(QDropEvent* event) override
    {
        if (event->source() != this) return;
        const auto from = event->mimeData()->data("application/x-personalapo-row").toInt();
        int to = 0;
        while (to < layout()->count() &&
            event->position().y() > layout()->itemAt(to)->geometry().center().y()) ++to;
        if (moved) moved(from, to);
        event->acceptProposedAction();
    }
};

QLabel* heading(const QString& text)
{
    auto* label = new QLabel(text);
    label->setProperty("heading", true);
    return label;
}

void clearLayout(QLayout* layout)
{
    while (auto* item = layout->takeAt(0))
    {
        if (auto* widget = item->widget())
        {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
}

QDoubleSpinBox* number(double lo, double hi, double value, const QString& suffix = {})
{
    auto* spin = new QDoubleSpinBox;
    spin->setRange(lo, hi);
    spin->setValue(value);
    spin->setSuffix(suffix);
    return spin;
}

QString clipName(const QString& name)
{
    return name.left(150);
}

class Window : public QMainWindow
{
public:
    Window(const QString& directory, const QString& snapshot)
        : documentPath_(directory + "/ui-drafts.json"), snapshotPath_(snapshot)
    {
        auto initial = readJson(documentPath_);
        writable_ = !QFile::exists(documentPath_) || (initial.isObject() && initial.object().value("version").toInt() == 1);
        data_ = initial.object();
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
        setWindowTitle("personalAPO");
        resize(860, 600);
        restoreGeometry(QByteArray::fromBase64(data_.value("geometry").toString().toLatin1()));
        setMinimumSize(800, 560);

        auto* central = new QWidget;
        auto* body = new QVBoxLayout(central);
        body->setContentsMargins(0, 0, 0, 0);
        body->setSpacing(0);
        auto* header = new QWidget;
        header->setObjectName("surface");
        auto* nav = new QHBoxLayout(header);
        nav->setContentsMargins(18, 0, 18, 0);
        nav->setSpacing(26);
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
        body->addWidget(header);
        body->addWidget(pages_, 1);
        connect(tabs, &QTabBar::currentChanged, pages_, &QStackedWidget::setCurrentIndex);
        connect(pages_, &QStackedWidget::currentChanged, tabs, &QTabBar::setCurrentIndex);

        createDevicesPage();
        programs_ = new ui::Programs(data_, [this] { save(); });
        pages_->addWidget(programs_);
        createSettingsPage();
        qApp->installEventFilter(this);
        backupIdle_.setSingleShot(true);
        backupIdle_.setInterval(1000);
        connect(&backupIdle_, &QTimer::timeout, this, [this] {
            if (gestureUndo_ && QApplication::mouseButtons().testFlag(Qt::LeftButton)) return;
            ++backupGeneration_;
            backedGeneration_.reset();
        });
        applyTimer_.setSingleShot(true);
        applyTimer_.setInterval(0);
        connect(&applyTimer_, &QTimer::timeout, this, [this] { applyPending(); });
        setCentralWidget(central);
        statusBar()->setSizeGripEnabled(false);
        dark_ = data_.value("theme").toString() == "Dark";
        theme_->setCurrentIndex(dark_ ? 1 : 0);
        ui::applyTheme(*this, dark_);
#ifndef PERSONAL_APO_INTEGRATED
        watcher_.addPath(QFileInfo(snapshotPath_).absolutePath());
        if (QFile::exists(snapshotPath_)) watcher_.addPath(snapshotPath_);
        const auto onSnapshot = [this] {
            if (QApplication::activeModalWidget()) pendingRefresh_ = true;
            else refreshDevices();
        };
        connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, onSnapshot);
        connect(&watcher_, &QFileSystemWatcher::fileChanged, this, onSnapshot);
#endif
        connect(qApp, &QApplication::focusChanged, this, [this] {
            if (pendingRefresh_ || !pendingApplies_.isEmpty() || closeAfterApply_)
                QTimer::singleShot(0, this, [this] {
                    if (!QApplication::activeModalWidget())
                    {
                        if (pendingRefresh_) refreshDevices();
                        if (!pendingApplies_.isEmpty()) applyTimer_.start();
                        else if (closeAfterApply_ && !applyInFlight_) close();
                    }
                });
        });
        refreshDevices();
        rebuildPresets();
        if (!writable_) QMessageBox::warning(this, "personalAPO", u"초안 저장 파일을 읽을 수 없어 덮어쓰기를 차단했습니다."_s);
    }

    void onManagerChanged()
    {
        if (QApplication::activeModalWidget()) pendingRefresh_ = true;
        else refreshDevices();
    }

    void closeForExit()
    {
        closeAfterApply_ = true;
        if (!QApplication::activeModalWidget()) close();
    }

    void activate(const QString& request)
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
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::MouseButtonPress) gestureUndo_ = false;
        else if (event->type() == QEvent::MouseButtonRelease && gestureUndo_) backupIdle_.start();
        return QMainWindow::eventFilter(watched, event);
    }

    void closeEvent(QCloseEvent* event) override
    {
        if (!closeAfterApply_ && data_.value("confirmClose").toBool() &&
            QMessageBox::question(this, "personalAPO", u"편집 창을 닫을까요? Manager는 계속 실행됩니다."_s) != QMessageBox::Yes)
            event->ignore();
        else
        {
            applyPending();
            if (applyInFlight_ || !pendingApplies_.isEmpty())
            {
                closeAfterApply_ = true;
                event->ignore();
                return;
            }
            data_["geometry"] = QString::fromLatin1(saveGeometry().toBase64());
            if (writable_) save();
            event->accept();
        }
    }

private:
    bool save()
    {
        data_["version"] = 1;
        if (writable_ && writeJson(documentPath_, data_)) return true;
        QMessageBox::warning(this, "personalAPO", u"초안 저장에 실패했습니다."_s);
        return false;
    }

    void createDevicesPage()
    {
        auto* page = new QWidget;
        auto* layout = new QHBoxLayout(page);
        layout->setContentsMargins(0, 0, 0, 0);
        auto* sidebar = new QScrollArea;
        sidebar->setObjectName("sidebar");
        sidebar->setWidgetResizable(true);
        sidebar->setMinimumWidth(190);
        sidebar->setMaximumWidth(210);
        sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* side = new QWidget;
        auto* lists = new QVBoxLayout(side);
        lists->setContentsMargins(6, 8, 6, 8);
        lists->setSpacing(4);
        outputs_ = new QListWidget;
        inputs_ = new QListWidget;
        for (auto* list : {outputs_, inputs_})
        {
            list->setObjectName("devices");
            list->setSpacing(1);
            list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
        auto* manage = new QPushButton(u"장치 관리…"_s);
        connect(manage, &QPushButton::clicked, this, [this] { openBatchDevices(); });
        lists->addWidget(manage);
        lists->addWidget(heading(u"출력 장치"_s));
        lists->addWidget(outputs_);
        lists->addSpacing(2);
        lists->addWidget(heading(u"입력 장치"_s));
        lists->addWidget(inputs_);
        lists->addStretch();
        sidebar->setWidget(side);
        layout->addWidget(sidebar, 1);

        auto* right = new QScrollArea;
        right->setWidgetResizable(true);
        auto* content = new QWidget;
        details_ = new QVBoxLayout(content);
        details_->setContentsMargins(18, 14, 18, 14);
        title_ = heading({});
        registration_ = new QLabel;
        title_->setTextFormat(Qt::PlainText);
        registration_->setTextFormat(Qt::PlainText);
        registration_->setWordWrap(true);
        details_->addWidget(title_);
        details_->addWidget(registration_);
        detailControls_ = new QWidget;
        auto* controls = new QVBoxLayout(detailControls_);
        controls->setContentsMargins(0,0,0,0);
        liveStatus_ = new QLabel;
        liveStatus_->setWordWrap(true);
        controls->addWidget(liveStatus_);

        auto* presetRow = new QHBoxLayout;
        devicePresets_ = new QComboBox;
        presetRow->addWidget(new QLabel(u"장치 프리셋"_s));
        presetRow->addWidget(devicePresets_, 1);
        auto* presetActions = new QToolButton;
        presetActions->setText(u"프리셋 작업"_s);
        presetActions->setPopupMode(QToolButton::InstantPopup);
        auto* presetMenu = new QMenu(presetActions);
        presetActions->setMenu(presetMenu);
        connect(devicePresets_, &QComboBox::activated, this, [this](int row) {
            if (devicePresets_->itemData(row).toBool()) createPreset(nodes_);
            else switchPreset(devicePresets_->itemText(row));
            rebuildDevicePresets();
        });
        addPresetActions(presetMenu);
        presetMenu->addAction(u"선택 프리셋 덮어쓰기"_s, this, [this] {
            const auto name = currentPreset();
            auto all = presets();
            if (!all.contains(name) || QMessageBox::question(this, "personalAPO",
                    u"선택 프리셋을 현재 초안으로 덮어쓸까요?"_s) != QMessageBox::Yes) return;
            auto preset = all.value(name).toObject();
            preset["nodes"] = nodes_;
            all[name] = preset;
            storePresets(all);
        });
        presetRow->addWidget(presetActions);
        details_->addLayout(presetRow);

        auto* general = new QWidget;
        general->setObjectName("nodeContainer");
        auto* editor = new QVBoxLayout(general);
        auto* toolbar = new QHBoxLayout;
        auto* otherActions = new QToolButton;
        otherActions->setIcon(ui::glyph(ui::Glyph::more));
        otherActions->setAccessibleName(u"노드 편집 작업"_s);
        otherActions->setPopupMode(QToolButton::InstantPopup);
        auto* editMenu = new QMenu(otherActions);
        otherActions->setMenu(editMenu);
        editMenu->addAction(u"붙여넣기"_s, this, [this] { pasteNode(); });
        editMenu->addAction(u"실행 취소"_s, this, [this] { step(undo_, redo_); });
        editMenu->addAction(u"다시 실행"_s, this, [this] { step(redo_, undo_); });
        auto* add = new QToolButton;
        add->setText(u"+ 노드 추가"_s);
        add->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(add);
        for (int i = 0; i < kinds.size(); ++i)
            menu->addAction(kinds[i], this, [this, i] {
                auto next = nodes_;
                QJsonObject node{{"kind", i}, {"name", kinds[i]}, {"enabled", true}};
                if (i == 8 || i == 9 || i == 11) node["enabled"] = false;
                if (i == 2) node["points"] = QJsonArray{};
                if (i == 4) node["channels"] = QJsonArray{};
                if (i == 5) node["matrix"] = QJsonObject{};
                if (i == 6) node["delayMs"] = 0;
                next.append(node);
                change(next);
            });
        menu->addSeparator();
        menu->addAction(u"설정 불러오기"_s, this, [this] { importApo(); });
        add->setMenu(menu);
        toolbar->addStretch();
        toolbar->addWidget(otherActions);
        editor->setContentsMargins(0, 0, 0, 0);
        nodePanel_ = new NodePanel;
        auto* nodeStack = new QVBoxLayout(nodePanel_);
        nodeStack->setContentsMargins(0, 0, 0, 0);
        nodeStack->setSpacing(8);
        nodePanel_->moved = [this](int from, int to) { moveNode(from, to); };
        editor->addWidget(nodePanel_);
        toolbar->insertWidget(0, add, 0, Qt::AlignLeft);
        editor->addLayout(toolbar);
        editor->addStretch();
        controls->addWidget(general, 1);
        details_->addWidget(detailControls_, 1);
        right->setWidget(content);
        layout->addWidget(right, 3);
        pages_->addWidget(page);
        for (auto* list : {outputs_, inputs_})
            connect(list, &QListWidget::currentItemChanged, this, [this, list, sidebar, side](QListWidgetItem* item) {
                if (!item) return;
                auto* other = list == outputs_ ? inputs_ : outputs_;
                const QSignalBlocker block(other);
                other->setCurrentItem(nullptr);
                const auto position = list->viewport()->mapTo(side, list->visualItemRect(item).center());
                sidebar->ensureVisible(position.x(), position.y(), 0, 16);
                preferred_ = item->data(Qt::UserRole).toString();
                select(preferred_);
            });
    }

    template<class F>
    void tool(QHBoxLayout* layout, const QString& title, F clicked)
    {
        auto* button = new QPushButton(title);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, clicked);
    }

    void syncDryRun()
    {
        const auto reply = requestManager(manager::ReadDryRun);
        dryRun_->setEnabled(reply == manager::DryRunOn || reply == manager::DryRunOff);
        dryRun_->setChecked(reply == manager::DryRunOn);
    }

    void applyBundleDefaults()
    {
        if (!writable_ || !snapshot_.ready) return;
        if (data_.value("bundleMapPending").toBool() && !snapshot_.devices.isEmpty())
        {
            auto devices = data_.value("devices").toObject();
            const auto all = presets();
            for (const auto& item : {qMakePair(QStringLiteral("Realtek"), QStringLiteral("스피커 기본")),
                    qMakePair(QStringLiteral("Criter CRT"), QStringLiteral("마이크 기본")),
                    qMakePair(QStringLiteral("GO link Max"), QStringLiteral("이어폰 기본"))})
            {
                const bool capture = item.second == u"마이크 기본"_s;
                const auto matches = [&](const Endpoint& d) {
                    return d.key.startsWith(capture ? "I:" : "O:") && d.name.contains(item.first, Qt::CaseInsensitive);
                };
                if (std::count_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(), matches) != 1) continue;
                const auto device = std::find_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(), matches);
                if (devices.contains(device->key) || !all.contains(item.second)) continue;
                const auto preset = all.value(item.second).toObject();
                devices[device->key] = QJsonObject{{"preset", item.second}, {"nodes", preset.value("nodes")},
                    {"bundlePending", preset.value("sourceEnabled")}};
            }
            data_["devices"] = devices;
            data_["bundleMapPending"] = false;
            save();
        }
        if (!snapshot_.registrationReady) return;
        const auto approved = approvedVst();
        const auto devices = data_.value("devices").toObject();
        for (const auto& endpoint : snapshot_.devices)
        {
            const auto entry = devices.value(endpoint.key).toObject();
            if (!entry.value("bundlePending").toBool() || powered(endpoint.key) ||
                endpoint.slot != u"연결 확인"_s || liveErrors_.contains(endpoint.key)) continue;
            const auto nodes = entry.value("nodes").toArray();
            const bool ready = std::all_of(nodes.cbegin(), nodes.cend(), [&](const QJsonValue& value) {
                const auto node = value.toObject();
                const auto file = node.value("pluginFile").toString();
                return node.value("kind").toInt() != 8 || !node.value("enabled").toBool(true) ||
                    (approved.contains(file) && !ui::trustedPluginPath(file).isEmpty());
            });
            if (ready && writingDevice_ != endpoint.key && !pendingApplies_.contains(endpoint.key))
                pendingApplies_.insert(endpoint.key, {true, true});
        }
        if (!pendingApplies_.isEmpty() && !applyInFlight_) applyTimer_.start();
    }

    void refreshDevices()
    {
        pendingRefresh_ = false;
        syncDryRun();
#ifndef PERSONAL_APO_INTEGRATED
        if (!watcher_.files().contains(snapshotPath_) && QFile::exists(snapshotPath_))
            watcher_.addPath(snapshotPath_);
#endif
        snapshot_ = readManager(snapshotPath_);
        const QSignalBlocker outputBlock(outputs_), inputBlock(inputs_);
        applyBundleDefaults();
        powerButtons_.clear();
        outputs_->clear();
        inputs_->clear();
        QListWidgetItem* choice = nullptr;
        QListWidgetItem* first = nullptr;
        for (const auto& device : snapshot_.devices)
        {
            const auto caption = device.name + (device.isDefault ? u" · 기본"_s : QString{});
            auto* item = new QListWidgetItem(device.key.startsWith("O:") ? outputs_ : inputs_);
            item->setData(Qt::AccessibleTextRole, caption);
            item->setData(Qt::UserRole, device.key);
            item->setToolTip(device.name + '\n' + device.key.mid(2));
            auto* row = new QWidget;
            auto* layout = new QHBoxLayout(row);
            layout->setContentsMargins(2, 0, 3, 0);
            layout->setSpacing(4);
            auto* power = new QToolButton;
            power->setObjectName("devicePower");
            power->setFixedSize(28, 30);
            power->setText(u"⏻"_s);
            power->setCheckable(true);
            power->setAccessibleName(u"%1 음향 처리 전원"_s.arg(device.name));
            power->setFocusPolicy(Qt::StrongFocus);
            powerButtons_.insert(device.key, power);
            layout->addWidget(power);
            auto* label = new QLabel(caption);
            label->setTextFormat(Qt::PlainText);
            label->setAttribute(Qt::WA_TransparentForMouseEvents);
            label->setMinimumWidth(0);
            label->setToolTip(item->toolTip());
            layout->addWidget(label, 1);
            row->setToolTip(item->toolTip());
            item->setSizeHint(QSize(0, 30));
            item->listWidget()->setItemWidget(item, row);
            connect(power, &QToolButton::clicked, this, [this, device](bool checked) {
                updateLiveControls();
                if (!snapshot_.registrationReady) openDeviceSelector(device.key);
                else if (device.slot == u"연결 없음"_s) openBatchDevices(device.key);
                else if (device.slot == u"연결 확인"_s) applyLive(checked, device.key);
                else QMessageBox::warning(this, "personalAPO", u"APO 슬롯을 조회할 수 없습니다. Manager 상태를 확인하세요."_s);
            });
            row->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(row, &QWidget::customContextMenuRequested, this, [this, row, device](QPoint point) {
                QMenu menu;
                auto* manage = menu.addAction(u"APO 등록 및 설치 모드…"_s);
                auto* remove = menu.addAction(u"APO 등록 해제…"_s);
                remove->setEnabled(device.slot == u"연결 확인"_s);
                const auto* chosen = menu.exec(row->mapToGlobal(point));
                if (chosen == manage || chosen == remove) openDeviceSelector(device.key, chosen == remove);
            });
            if (!first) first = item;
            if (device.key == preferred_) choice = item;
        }
        for (auto* list : {outputs_, inputs_})
        {
            int height = 2 * list->frameWidth();
            for (int row = 0; row < list->count(); ++row) height += list->sizeHintForRow(row) + 2 * list->spacing();
            list->setFixedHeight(height);
            list->setVisible(list->count() != 0);
        }
        if (!choice) choice = first;
        if (choice) choice->listWidget()->setCurrentItem(choice);
        select(choice ? choice->data(Qt::UserRole).toString() : QString{});
        QList<QPair<QString, QString>> devices;
        for (const auto& endpoint : snapshot_.devices)
            devices.append({endpoint.key, (endpoint.key.startsWith("O:") ? u"출력 · "_s : u"입력 · "_s) + endpoint.name});
        programs_->refreshDevices(devices);
        diagnostics_->setPlainText(snapshot_.ready ? snapshot_.status : u"Manager 상태를 받을 수 없습니다."_s);
        statusBar()->showMessage(snapshot_.ready ? u"Manager 상태 수신 · 초안 편집 · 실제 DSP 작동 미검증"_s
            : u"Manager 상태 없음 · 프리셋과 환경 설정 사용 가능"_s);
    }

    void openBatchDevices(const QString& selected = {})
    {
        requestManager(manager::RefreshStatus);
        const auto current = readManager(snapshotPath_);
        if (!current.registrationReady || ui::installedDevSelectorPath().isEmpty())
        {
            QMessageBox::warning(this, "personalAPO", u"개발용 APO 전역 등록 및 Manager 상태를 확인하세요."_s);
            return;
        }
        if (current.devices.isEmpty())
        {
            QMessageBox::information(this, "personalAPO", current.deviceReadIncomplete ?
                u"장치 목록 조회에 실패했습니다. 환경 설정의 장치 진단을 확인하세요."_s :
                u"활성 입출력 장치가 없습니다."_s);
            return;
        }
        QDialog dialog(this);
        dialog.setWindowTitle(u"장치 APO 관리"_s);
        dialog.resize(560, 460);
        auto* layout = new QVBoxLayout(&dialog);
        layout->addWidget(new QLabel(u"체크된 장치에 APO를 설치합니다. 메인 화면 전원은 EQ 적용을 제어합니다."_s));
        auto* area = new QScrollArea;
        area->setWidgetResizable(true);
        auto* content = new QWidget;
        auto* group = new QVBoxLayout(content);
        area->setWidget(content);
        layout->addWidget(area);
        auto* advanced = new QToolButton;
        advanced->setText(u"고급 설정 · 설치 모드"_s);
        advanced->setCheckable(true);
        advanced->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        advanced->setArrowType(Qt::RightArrow);
        layout->addWidget(advanced);
        static const QRegularExpression guidSyntax(QStringLiteral(R"(\A\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\}\z)"));
        struct Row { Endpoint device; QCheckBox* enabled; QComboBox* mode; bool installed; };
        QList<Row> rows;
        for (const bool input : {false, true})
        {
            group->addWidget(heading(input ? u"입력 장치"_s : u"출력 장치"_s));
            for (const auto& endpoint : current.devices)
            {
                if (endpoint.key.startsWith("I:") != input) continue;
                const bool installed = endpoint.slot == u"연결 확인"_s;
                const bool known = guidSyntax.match(endpoint.guid).hasMatch() &&
                    (installed || endpoint.slot == u"연결 없음"_s);
                auto* row = new QHBoxLayout;
                auto* enabled = new ui::KeyboardCheckBox(endpoint.name + u" · "_s + endpoint.slot);
                enabled->setEnabled(known);
                enabled->setChecked(installed || (known && endpoint.key == selected));
                row->addWidget(enabled, 1);
                auto* mode = new QComboBox;
                mode->addItems({u"기존 / 원본 기본 모드"_s, "LFX/GFX", "SFX/MFX", "SFX/EFX"});
                auto* planned = new QLabel;
                const auto updatePlanned = [planned, enabled, installed] {
                    planned->setText(enabled->isChecked() == installed ? u"유지"_s :
                        enabled->isChecked() ? u"등록 예정"_s : u"해제 예정"_s);
                };
                updatePlanned();
                connect(enabled, &QCheckBox::toggled, planned, updatePlanned);
                row->addWidget(planned);
                mode->setAccessibleName(u"%1 설치 모드"_s.arg(endpoint.name));
                mode->setVisible(false);
                mode->setEnabled(known && enabled->isChecked());
                connect(advanced, &QToolButton::toggled, mode, &QWidget::setVisible);
                connect(enabled, &QCheckBox::toggled, mode, &QWidget::setEnabled);
                row->addWidget(mode);
                group->addLayout(row);
                rows.append({endpoint, enabled, mode, installed});
            }
        }
        group->addStretch();
        auto* selection = new QHBoxLayout;
        for (const bool checked : {true, false})
        {
            auto* action = new QPushButton(checked ? u"전체 선택"_s : u"전체 해제"_s);
            selection->addWidget(action);
            connect(action, &QPushButton::clicked, &dialog, [rows, checked] {
                for (const auto& row : rows)
                    if (row.enabled->isEnabled()) row.enabled->setChecked(checked);
            });
        }
        layout->insertLayout(1, selection);
        connect(advanced, &QToolButton::toggled, advanced, [advanced](bool open) {
            advanced->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        });
        auto* actions = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        actions->button(QDialogButtonBox::Ok)->setText(u"적용"_s);
        actions->button(QDialogButtonBox::Cancel)->setText(u"취소"_s);
        layout->addWidget(actions);
        connect(actions, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(actions, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        dialog.setStyleSheet(styleSheet());
        if (dialog.exec() != QDialog::Accepted) return;
        QStringList operations;
        for (const auto& row : rows)
        {
            const bool requested = row.enabled->isChecked();
            const int mode = requested ? row.mode->currentIndex() : 0;
            if (!row.enabled->isEnabled() || (row.installed == requested && !mode)) continue;
            operations.append(QStringLiteral("%1,%2,%3,%4,%5")
                .arg(row.device.key.left(1), row.device.guid, row.installed ? "1" : "0", requested ? "1" : "0",
                    mode ? QString::number(mode - 1) : QStringLiteral("k")));
        }
        if (!operations.isEmpty()) openDeviceSelector({}, false, operations.join(';'));
    }

    void openDeviceSelector(const QString& id, bool remove = false, const QString& batch = {})
    {
#ifdef Q_OS_WIN
        const auto path = ui::installedDevSelectorPath();
        if (path.isEmpty())
        {
            QMessageBox::information(this, "personalAPO",
                u"personalAPO 개발용 APO 설치를 확인할 수 없습니다. 관리자 PowerShell에서 "
                u"Install-DevApo.ps1로 승인된 자체 패키지를 설치한 뒤 Manager 상태를 갱신하세요. "
                u"절차는 docs/WINDOWS-DEV-APO.md에 있습니다. 기존 Equalizer APO가 있으면 개발 설치가 중단됩니다."_s);
            return;
        }
        const auto latest = readManager(snapshotPath_);
        const auto device = std::find_if(latest.devices.cbegin(), latest.devices.cend(),
            [&](const Endpoint& endpoint) { return endpoint.key == id; });
        static const QRegularExpression guidPattern(QStringLiteral(
            R"(\A\{[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\}\z)"));
        if (!latest.registrationReady || (batch.isEmpty() && (device == latest.devices.cend() ||
            !guidPattern.match(device->guid).hasMatch())))
        {
            QMessageBox::warning(this, "personalAPO", u"전역 APO 등록 또는 선택한 활성 장치를 확인할 수 없습니다. Manager 상태를 새로 고침하세요."_s);
            return;
        }
        const auto parameters = (batch.isEmpty() ? u"--personalapo-device "_s + device->guid +
            (id.startsWith("I:") ? u" input "_s : u" output "_s) +
            (remove ? u"remove"_s : u"manage"_s) : u"--personalapo-batch "_s + batch).toStdWString();
        const auto directory = QFileInfo(path).absoluteDir();
        if (!QFileInfo::exists(directory.filePath("EqualizerAPO.dll")) ||
            !QFileInfo::exists(directory.filePath("Qt6Core.dll")) ||
            !QFileInfo::exists(directory.filePath("Qt6Widgets.dll")) ||
            !QFileInfo::exists(directory.filePath("qt/platforms/qwindows.dll")))
        {
            QMessageBox::warning(this, "personalAPO",
                u"APO DLL 또는 Device Selector의 Qt 런타임이 없습니다. 개발용 패키지와 설치 경로를 확인하세요."_s);
            return;
        }
        if (QMessageBox::question(this, "personalAPO",
                u"선택한 장치의 APO 등록을 변경할까요? 적용에 관리자 승인이 필요합니다."_s,
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        if (path != ui::installedDevSelectorPath())
        {
            QMessageBox::warning(this, "personalAPO", u"설치 경로가 바뀌었습니다. 다시 시도하세요."_s);
            return;
        }
        const auto executable = QDir::toNativeSeparators(path).toStdWString();
        const auto workingDirectory = QDir::toNativeSeparators(directory.absolutePath()).toStdWString();
        SHELLEXECUTEINFOW open{};
        open.cbSize = sizeof(open);
        open.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOCLOSEPROCESS;
        open.hwnd = reinterpret_cast<HWND>(winId());
        open.lpVerb = L"runas";
        open.lpFile = executable.c_str();
        open.lpParameters = parameters.c_str();
        open.lpDirectory = workingDirectory.c_str();
        open.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&open))
            QMessageBox::information(this, "personalAPO", GetLastError() == ERROR_CANCELLED
                ? u"장치 관리가 취소되었습니다."_s : u"Device Selector를 열 수 없습니다."_s);
        else if (open.hProcess)
        {
            auto* notifier = new QWinEventNotifier(open.hProcess, this);
            connect(notifier, &QObject::destroyed, [handle = open.hProcess] { CloseHandle(handle); });
            connect(notifier, &QWinEventNotifier::activated, this, [this, notifier, id, remove, handle = open.hProcess] {
                DWORD exitCode{};
                const bool completed = GetExitCodeProcess(handle, &exitCode) && exitCode == 0;
                notifier->setEnabled(false);
                notifier->deleteLater();
                const bool refreshed = requestManager(manager::RefreshStatus) == manager::Refreshed;
                refreshDevices();
                if (!completed)
                    statusBar()->showMessage(u"장치 등록 작업이 실패했거나 취소되었습니다."_s);
                else if (!refreshed)
                    statusBar()->showMessage(u"Device Selector가 종료되었습니다. Manager 상태를 새로 고침하세요."_s);
                else if (!id.isEmpty())
                {
                    const auto device = std::find_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(),
                        [&](const Endpoint& endpoint) { return endpoint.key == id; });
                    if (remove)
                    {
                        statusBar()->showMessage(device != snapshot_.devices.cend() && device->slot == u"연결 없음"_s
                            ? u"장치 슬롯 등록 해제 확인 · 실제 음향 처리는 미검증"_s
                            : u"장치 등록 해제 결과를 확인할 수 없습니다."_s);
                        return;
                    }
                    statusBar()->showMessage(device != snapshot_.devices.cend() && device->slot == u"연결 확인"_s
                        ? u"장치 슬롯 연결 확인 · 전원 버튼을 다시 눌러 자동 적용을 켜세요."_s
                        : u"선택 장치의 APO 슬롯 연결을 확인하지 못했습니다. 장치 선택 및 설치 결과를 확인하세요."_s);
                }
            });
        }
#else
        Q_UNUSED(id);
        Q_UNUSED(remove);
        Q_UNUSED(batch);
#endif
    }

    bool powered(const QString& id) const
    {
        return data_.value("liveConfig").toObject().value("devices").toObject().contains(id);
    }

    void queueApply()
    {
        if (key_.isEmpty() || (!powered(key_) && writingDevice_ != key_) ||
            (writingDevice_ == key_ && !writingEnabled_)) return;
        backupIdle_.start();
        if (!pendingApplies_.contains(key_)) pendingApplies_.insert(key_, {true, true});
        if (!applyInFlight_) applyTimer_.start();
    }

    void applyPending()
    {
        if (applyInFlight_ || pendingApplies_.isEmpty()) return;
        const auto* modal = QApplication::activeModalWidget();
        if (modal && modal->objectName() != "VSTPluginFilterGUIDialog") return;
        auto first = pendingApplies_.begin();
        const auto id = first.key();
        const auto request = first.value();
        pendingApplies_.erase(first);
        applyLive(request.first, id, request.second);
        if (!applyInFlight_ && !pendingApplies_.isEmpty()) applyTimer_.start();
        else if (!applyInFlight_ && closeAfterApply_ && !QApplication::activeModalWidget()) QTimer::singleShot(0, this, [this] { close(); });
    }

    void updateLiveControls()
    {
        const auto path = ui::installedConfigPath();
        const auto live = data_.value("liveConfig").toObject();
        const bool validPath = !path.isEmpty() && (live.isEmpty() || live.value("path").toString() == path);
        bool unchanged = validPath;
        if (validPath && !live.isEmpty())
        {
            const auto config = ui::readConfig(path);
            unchanged = config.error.isEmpty() &&
                ui::configHash(config.bytes) == live.value("hash").toString().toLatin1();
        }
        for (const auto& device : snapshot_.devices)
        {
            auto* button = powerButtons_.value(device.key);
            if (!button) continue;
            const bool linked = device.slot == u"연결 확인"_s;
            button->setEnabled(true);
            const QSignalBlocker block(button);
            button->setChecked(linked && snapshot_.registrationReady && unchanged && powered(device.key));
        }
        if (!liveStatus_) return;
        liveStatus_->setVisible((!validPath && !key_.isEmpty()) || (validPath && !unchanged) || liveErrors_.contains(key_));
        if (!validPath && !key_.isEmpty())
        {
            liveStatus_->setText(u"설치된 로컬 설정 경로를 확인하세요."_s);
            return;
        }
        if (validPath && !unchanged)
        {
            liveStatus_->setText(u"설정 파일이 외부에서 변경되었거나 읽을 수 없습니다."_s);
            return;
        }
        if (liveErrors_.contains(key_))
        {
            liveStatus_->setText(liveErrors_.value(key_));
            return;
        }
        liveStatus_->clear();
    }

    void applyLive(bool enabled, const QString& id, bool automatic = false)
    {
        if (applyInFlight_)
        {
            pendingApplies_.insert(id, {enabled, automatic});
            return;
        }
        const auto fail = [this, automatic, id](const QString& reason) {
            if (automatic) liveErrors_.insert(id, reason);
            updateLiveControls();
            if (automatic) statusBar()->showMessage(reason);
            else QMessageBox::warning(this, "personalAPO", reason);
        };
        const auto path = ui::installedConfigPath();
        auto live = data_.value("liveConfig").toObject();
        if (path.isEmpty() || !writable_ ||
            (!live.isEmpty() && live.value("path").toString() != path))
        {
            fail(!writable_ ? u"초안 파일을 쓸 수 없어 자동 적용을 시작할 수 없습니다."_s :
                u"설치된 로컬 설정 경로를 확인할 수 없거나 이전 설정 경로와 다릅니다."_s);
            return;
        }
        const auto available = [enabled](const ManagerSnapshot& snapshot, const QString& id) {
            if (enabled && !snapshot.registrationReady) return QString{};
            const auto selected = std::find_if(snapshot.devices.cbegin(), snapshot.devices.cend(),
                [&](const Endpoint& device) { return device.key == id; });
            if (selected == snapshot.devices.cend() || selected->slot != u"연결 확인"_s ||
                selected->guid.isEmpty()) return QString{};
            const auto matches = std::count_if(snapshot.devices.cbegin(), snapshot.devices.cend(),
                [&](const Endpoint& device) { return device.guid.compare(selected->guid, Qt::CaseInsensitive) == 0; });
            return matches == 1 ? selected->guid : QString{};
        };
        const auto entry = data_.value("devices").toObject().value(id).toObject();
        const auto latest = readManager(snapshotPath_);
        if (enabled && !latest.registrationReady)
        {
            fail(u"Manager에서 APO 전역 등록을 확인하지 못했습니다. 원본 설치 및 Manager 버전을 확인하세요."_s);
            return;
        }
        const auto guid = available(latest, id);
        if (guid.isEmpty())
        {
            fail(u"활성 장치의 APO 슬롯 또는 Endpoint GUID를 확인하지 못했습니다."_s);
            return;
        }
        auto applied = live.value("devices").toObject();
        if (!enabled && !applied.contains(id)) { updateLiveControls(); return; }
        const auto backup = backupDirectory();
        const auto expected = live.value("hash").toString().toLatin1();
        const auto originalHash = live.value("originalHash").toString().toLatin1();
        const auto generation = backupGeneration_;
        const bool checkpoint = !automatic || live.isEmpty() || !backedGeneration_;

        const auto nodes = entry.value("nodes").toArray();
        const auto snapshotPath = snapshotPath_;
        const auto approved = approvedVst();
        struct WriteResult { QString error; QByteArray before, after; };
        auto* worker = new QFutureWatcher<WriteResult>(this);
        applyInFlight_ = true;
        writingDevice_ = id;
        writingEnabled_ = enabled;
        connect(worker, &QFutureWatcher<WriteResult>::finished, this,
            [this, worker, fail, path, live, applied, enabled, id, entry, generation, checkpoint]() mutable {
                const auto result = worker->result();
                worker->deleteLater();
                if (!result.error.isEmpty()) fail(result.error);
                else
                {
                    if (checkpoint && result.before != result.after && generation == backupGeneration_)
                        backedGeneration_ = generation;
                    finishApply(path, live, applied, enabled, id, entry, result.before, result.after, fail);
                }
                applyInFlight_ = false;
                writingDevice_.clear();
                if (!pendingApplies_.isEmpty()) applyTimer_.start();
                else if (closeAfterApply_ && !QApplication::activeModalWidget()) QTimer::singleShot(0, this, [this] { close(); });
            });
        const auto write = [path, backup, expected, nodes, id, guid, enabled, snapshotPath, available, approved, checkpoint, originalHash] {
            const auto current = ui::readConfig(path);
            if (!current.error.isEmpty()) return WriteResult{current.error, {}, {}};
            const auto result = ui::prepareConfig(current.bytes, expected, guid, nodes, enabled, approved);
            if (!result.error.isEmpty()) return WriteResult{result.error, {}, {}};
            if (ui::installedConfigPath() != path || available(readManager(snapshotPath), id) != guid)
                return WriteResult{u"설정 경로 또는 장치 상태가 변경되었습니다."_s, {}, {}};
            const auto error = current.bytes == result.bytes ? QString{} :
                ui::replaceConfig(path, backup, current.bytes, result.bytes, checkpoint,
                    originalHash.isEmpty() ? ui::configHash(current.bytes) : originalHash);
            return WriteResult{error, current.bytes, result.bytes};
        };
        QPromise<WriteResult> promise;
        worker->setFuture(promise.future());
        QThreadPool::globalInstance()->start([write, promise = std::move(promise)]() mutable {
            promise.start();
            promise.addResult(write());
            promise.finish();
        });
    }

    void finishApply(const QString& path, const QJsonObject& live, QJsonObject applied, bool enabled,
        const QString& id, const QJsonObject& entry, const QByteArray& before, const QByteArray& after,
        const std::function<void(const QString&)>& fail)
    {
        if (enabled) applied[id] = entry.value("preset").toString();
        auto devices = data_.value("devices").toObject();
        auto draftEntry = devices.value(id).toObject();
        const bool pending = draftEntry.contains("bundlePending");
        if (!enabled) applied.remove(id);
        if (pending)
        {
            draftEntry.remove("bundlePending");
            devices[id] = draftEntry;
            data_["devices"] = devices;
        }
        data_["liveConfig"] = QJsonObject{{"path", path}, {"hash", QString::fromLatin1(ui::configHash(after))},
            {"devices", applied}, {"originalHash", live.isEmpty()
                ? QString::fromLatin1(ui::configHash(before)) : live.value("originalHash").toString()}};
        data_["lastBackupOriginal"] = data_.value("liveConfig").toObject().value("originalHash");
        if (data_.value("liveConfig").toObject() != live && !save())
        {
            const auto rollback = after == before ? QString{} : ui::replaceConfig(path, backupDirectory(), after, before, false);
            if (live.isEmpty()) data_.remove("liveConfig");
            else data_["liveConfig"] = live;
            fail(rollback.isEmpty() ? u"관리 정보 저장 실패로 이전 설정을 복원했습니다."_s :
                u"관리 정보 저장 및 설정 복원에 실패했습니다. 백업을 확인하십시오."_s);
            return;
        }
        liveErrors_.remove(id);
        updateLiveControls();
        statusBar()->showMessage(u"설정 파일 교체 완료 · 실제 음향 처리는 미검증"_s, 5000);
    }

    void select(const QString& key)
    {
        const bool changed = key_ != key;
        key_ = key;
        detailControls_->setVisible(!key.isEmpty());
        updateLiveControls();
        if (key.isEmpty())
        {
            title_->setText(u"활성 장치 없음"_s);
            registration_->setText(u"Manager를 실행하거나 활성 입출력 장치를 연결하세요."_s);
        }
        else
        {
            for (const auto& device : snapshot_.devices)
                if (device.key == key)
                {
                    title_->setText(device.name);
                    registration_->setText(u"APO 슬롯: %1  ·  자동 복구 적용 대상: %2 (트레이에서 설정)"_s
                        .arg(device.slot, device.target ? u"지정됨"_s : u"지정되지 않음"_s));
                    break;
                }
        }
        if (changed)
        {
            nodes_ = draft().value("nodes").toArray();
            undo_.clear();
            redo_.clear();
            rebuildNodes();
            rebuildDevicePresets();
        }
    }

    QJsonObject draft() const { return data_.value("devices").toObject().value(key_).toObject(); }
    void updateDraft(const QString& field, const QJsonValue& value)
    {
        if (key_.isEmpty()) return;
        auto devices = data_.value("devices").toObject();
        auto entry = draft();
        if (field == "nodes" || field == "preset") entry.remove("bundlePending");
        entry[field] = value;
        devices[key_] = entry;
        data_["devices"] = devices;
        if (save() && (field == "nodes" || field == "preset")) queueApply();
    }

    void change(const QJsonArray& next, bool rebuild = true, bool continuous = false)
    {
        if (key_.isEmpty() || next == nodes_) return;
        const bool gesture = continuous && QApplication::mouseButtons().testFlag(Qt::LeftButton);
        if (!gesture || !gestureUndo_)
        {
            if (undo_.size() == 50) undo_.removeFirst();
            undo_.append(nodes_);
        }
        gestureUndo_ = gesture;
        redo_.clear();
        nodes_ = next;
        updateDraft("nodes", nodes_);
        if (rebuild) rebuildNodes();
    }

    void step(QList<QJsonArray>& from, QList<QJsonArray>& to)
    {
        if (key_.isEmpty() || from.isEmpty()) return;
        to.append(nodes_);
        nodes_ = from.takeLast();
        updateDraft("nodes", nodes_);
        rebuildNodes();
    }

    void replace(int index, const QJsonObject& node)
    {
        auto next = nodes_;
        next.replace(index, node);
        change(next);
    }

    void moveNode(int from, int insertion)
    {
        if (from < 0 || from >= nodes_.size() || insertion < 0 || insertion > nodes_.size()) return;
        auto next = nodes_;
        const auto node = next.takeAt(from);
        next.insert(insertion > from ? insertion - 1 : insertion, node);
        change(next);
    }

    void pasteNode()
    {
        const auto* mime = QApplication::clipboard()->mimeData();
        const auto doc = QJsonDocument::fromJson(mime->data("application/x-personalapo-node"));
        if (!doc.isObject() || !doc.object().contains("kind")) return;
        auto next = nodes_;
        next.append(ui::requirePluginReview(QJsonArray{doc.object()}).first());
        change(next);
    }

    QJsonObject readImportedPreset(const QString& path)
    {
        if (QFileInfo(path).suffix().compare("txt", Qt::CaseInsensitive) == 0)
        {
            auto nodes = ui::importFile(path);
            if (nodes.isEmpty()) return {};
            const auto source = nodes.takeAt(0).toObject();
            return {{"nodes", nodes}, {"sourceBytes", source.value("sourceBytes")},
                {"sourcePath", source.value("sourcePath")}};
        }
        const auto incoming = readJson(path).object();
        if (incoming.value("version").toInt() != 1) return {};
        auto preset = incoming.value("preset").toObject();
        if (!preset.value("nodes").isArray()) return {};
        auto nodes = preset.value("nodes").toArray();
        for (qsizetype i = nodes.size(); i > 0;)
        {
            const auto node = nodes.at(--i).toObject();
            if (node.contains("sourceBytes") && node.contains("sourcePath") && node.value("kind").toInt() == 11)
            {
                preset["sourceBytes"] = node.value("sourceBytes");
                preset["sourcePath"] = node.value("sourcePath");
                nodes.removeAt(i);
            }
        }
        preset["nodes"] = ui::requirePluginReview(nodes);
        return preset;
    }

    void importApo()
    {
        const auto path = QFileDialog::getOpenFileName(this, u"설정 불러오기"_s, {}, "APO / personalAPO (*.txt *.json)");
        if (path.isEmpty()) return;
        const auto imported = readImportedPreset(path);
        if (imported.isEmpty())
        {
            QMessageBox::warning(this, "personalAPO", u"지원하는 설정 파일을 열 수 없습니다."_s);
            return;
        }
        QMessageBox choice(QMessageBox::Question, u"설정 불러오기"_s, u"현재 노드에 어떻게 반영할까요?"_s, QMessageBox::Cancel, this);
        auto* append = choice.addButton(u"추가"_s, QMessageBox::ActionRole);
        auto* replace = choice.addButton(u"교체"_s, QMessageBox::ActionRole);
        choice.exec();
        if (choice.clickedButton() != append && choice.clickedButton() != replace) return;
        auto next = choice.clickedButton() == replace ? QJsonArray{} : nodes_;
        for (const auto& node : imported.value("nodes").toArray()) next.append(node);
        auto sources = draft().value("importSources").toArray();
        if (choice.clickedButton() == replace) sources = {};
        if (imported.contains("sourceBytes"))
            sources.append(QJsonObject{{"sourcePath", imported.value("sourcePath")}, {"sourceBytes", imported.value("sourceBytes")}});
        updateDraft("importSources", sources);
        change(next);
    }

    void rebuildNodes()
    {
        auto* panel = static_cast<QVBoxLayout*>(nodePanel_->layout());
        clearLayout(panel);
        for (int i = 0; i < nodes_.size(); ++i)
        {
            const auto node = nodes_[i].toObject();
            const int kind = node.value("kind").toInt(11);
            auto* card = new QWidget;
            card->setObjectName("node");
            auto* outer = new QVBoxLayout(card);
            outer->setContentsMargins(8, 6, 8, 6);
            auto* header = new QHBoxLayout;
            auto* handle = new DragHandle(i, nodePanel_);
            header->addWidget(handle);
            auto* enabled = new ui::ToggleSwitch;
            enabled->setProperty("nodeControl", true);
            enabled->setChecked(node.value("enabled").toBool(true));
            enabled->setAccessibleName(u"노드 활성 상태"_s);
            header->addWidget(enabled);
            const auto title = node.value("name").toString(kinds.value(kind, kinds.last()));
            auto* name = new QLabel(title);
            name->setTextFormat(Qt::PlainText);
            header->addWidget(name);
            header->addWidget(new ui::HelpButton(ui::nodeHelp(kind, node.value("pluginFile").toString())));
            auto* value = new QLabel(ui::nodeSummary(node));
            value->setTextFormat(Qt::PlainText);
            value->setProperty("muted", true);
            header->addWidget(value);
            header->addStretch();
            auto* fold = new QToolButton;
            const bool expanded = node.value("expanded").toBool();
            fold->setProperty("nodeControl", true);
            fold->setIcon(ui::glyph(expanded ? ui::Glyph::collapse : ui::Glyph::expand));
            fold->setFocusPolicy(Qt::StrongFocus);
            fold->setAccessibleName(expanded ? u"접기"_s : u"펼치기"_s);
            header->addWidget(fold);
            auto* more = new QToolButton;
            more->setProperty("nodeControl", true);
            more->setIcon(ui::glyph(ui::Glyph::more));
            more->setFocusPolicy(Qt::StrongFocus);
            more->setAccessibleName(u"노드 메뉴"_s);
            more->setPopupMode(QToolButton::InstantPopup);
            auto* menu = new QMenu(more);
            more->setMenu(menu);
            header->addWidget(more);
            outer->addLayout(header);
            connect(fold, &QToolButton::clicked, this, [this, i, node, expanded]() mutable {
                auto updated = nodes_.at(i).toObject();
                updated["expanded"] = !expanded;
                nodes_.replace(i, updated);
                updateDraft("nodes", nodes_);
                rebuildNodes();
            });
            connect(enabled, &QCheckBox::toggled, this, [this, i, card, kind, expanded](bool checked) {
                auto next = nodes_;
                auto updated = next.at(i).toObject();
                updated["enabled"] = checked;
                next.replace(i, updated);
                change(next, false);
                if (expanded && kind == 1)
                    QTimer::singleShot(150, card, [this] { rebuildNodes(); });
            });
            menu->addAction(u"이름 변경"_s, this, [this, i, node, title] {
                bool ok = false;
                const auto name = QInputDialog::getText(this, u"이름 변경"_s, u"노드 이름"_s, QLineEdit::Normal, title, &ok);
                if (!ok || name.trimmed().isEmpty()) return;
                auto updated = nodes_.at(i).toObject();
                updated["name"] = clipName(name);
                replace(i, updated);
            });
            menu->addAction(u"복제"_s, this, [this, i, node] {
                auto next = nodes_;
                next.insert(i + 1, nodes_.at(i));
                change(next);
            });
            menu->addAction(u"복사"_s, this, [this, i] {
                auto* mime = new QMimeData;
                mime->setData("application/x-personalapo-node", QJsonDocument(nodes_.at(i).toObject()).toJson());
                QApplication::clipboard()->setMimeData(mime);
            });
            menu->addAction(u"위로 이동"_s, this, [this, i] { moveNode(i, i - 1); });
            menu->addAction(u"아래로 이동"_s, this, [this, i] { moveNode(i, i + 2); });
            menu->addAction(u"삭제"_s, this, [this, i] {
                auto next = nodes_;
                next.removeAt(i);
                change(next);
            });
            if (expanded) nodeDetails(outer, i, kind, node, value);
            panel->addWidget(card);
        }
    }

    QSet<QString> approvedVst() const
    {
        QSet<QString> files;
        for (const auto& entry : data_.value("approvedVst").toArray()) files.insert(entry.toString());
        return files;
    }

    void vstDetails(QVBoxLayout* layout, int index, const QJsonObject& node)
    {
        const auto plugin = node.value("pluginFile").toString();
        const auto path = ui::trustedPluginPath(plugin);
        const bool approved = !path.isEmpty() && approvedVst().contains(plugin) && !node.value("pluginReview").toBool();
        auto* name = new QLabel(plugin.isEmpty() ? u"선택한 플러그인 없음"_s : plugin);
        name->setTextFormat(Qt::PlainText);
        layout->addWidget(name);
        auto* select = new QPushButton(u"보호된 VST2 DLL 선택…"_s);
        layout->addWidget(select);
        connect(select, &QPushButton::clicked, this, [this, index] {
            const auto root = ui::protectedVstRoot();
            if (root.isEmpty()) { QMessageBox::warning(this, "personalAPO", u"개발용 APO 설치를 확인하세요."_s); return; }
            const auto chosen = QFileDialog::getOpenFileName(this, u"VST2 x64 DLL 선택"_s, root, "VST2 (*.dll)");
            if (chosen.isEmpty()) return;
            const auto file = QDir(root).relativeFilePath(chosen);
            if (ui::trustedPluginPath(file).isEmpty())
            {
                QMessageBox::warning(this, "personalAPO", u"보호된 VSTPlugins 폴더의 x64 DLL을 선택하세요."_s);
                return;
            }
            auto updated = nodes_.at(index).toObject();
            if (updated.value("pluginFile").toString() != file) updated.remove("pluginState");
            updated["pluginFile"] = file;
            updated["name"] = QFileInfo(file).completeBaseName();
            replace(index, updated);
        });
        if (!approved)
        {
            auto* approve = new QPushButton(path.isEmpty() ? u"DLL 미배치 또는 호환성 확인 실패"_s : u"이 DLL의 실행 승인…"_s);
            approve->setEnabled(!path.isEmpty());
            layout->addWidget(approve);
            connect(approve, &QPushButton::clicked, this, [this, plugin, index] {
                if (ui::trustedPluginPath(plugin).isEmpty() ||
                    QMessageBox::question(this, "personalAPO",
                        u"신뢰하는 DLL인가요? 활성 VST 노드는 오디오 엔진에서 이 DLL을 실행합니다.\n%1"_s.arg(plugin),
                        QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
                auto approved = data_.value("approvedVst").toArray();
                if (!approved.contains(plugin)) approved.append(plugin);
                data_["approvedVst"] = approved;
                if (nodes_.at(index).toObject().value("pluginReview").toBool())
                {
                    auto reviewed = nodes_.at(index).toObject();
                    reviewed.remove("pluginReview");
                    replace(index, reviewed);
                }
                else
                {
                    save();
                    rebuildNodes();
                    queueApply();
                }
                applyBundleDefaults();
            });
        }
        const auto store = [this, index, plugin](const QString& state) {
            if (index >= nodes_.size() || !ui::validPluginState(state)) return;
            auto next = nodes_;
            auto updated = next.at(index).toObject();
            if (updated.value("pluginFile").toString() != plugin) return;
            updated["pluginState"] = state;
            next.replace(index, updated);
            change(next, false, true);
        };
        auto* text = new QPushButton(u"파라미터 / ChunkData 편집…"_s);
        layout->addWidget(text);
        connect(text, &QPushButton::clicked, this, [this, index, store] {
            bool ok = false;
            const auto value = QInputDialog::getMultiLineText(this, u"VST 설정"_s,
                u"원본 VSTPlugin의 파라미터 이름/값 또는 ChunkData를 입력하세요."_s,
                nodes_.at(index).toObject().value("pluginState").toString(), &ok);
            if (!ok) return;
            if (!ui::validPluginState(value.trimmed()))
                QMessageBox::warning(this, "personalAPO", u"파라미터 또는 ChunkData 형식이 올바르지 않습니다."_s);
            else store(value.trimmed());
        });
        if (approved && ui::validPluginState(node.value("pluginState").toString()))
        {
            if (auto* editor = ui::inlineVst(path, node.value("pluginState").toString(), store))
                layout->addWidget(editor);
        }
    }

    void nodeDetails(QVBoxLayout* layout, int index, int kind, const QJsonObject& node, QLabel* summary)
    {
        if (auto* editor = ui::inlineEditor(node, ui::installedConfigPath(),
            [this, index, summary, owner = layout->parentWidget()](const QJsonObject& edited) {
                if (owner->isHidden() || index >= nodes_.size()) return;
                auto next = nodes_;
                auto latest = next.at(index).toObject();
                latest["editorParameters"] = edited.value("editorParameters");
                if (latest.contains("text")) latest["legacyText"] = latest.take("text");
                next.replace(index, latest);
                change(next, false, true);
                summary->setText(ui::nodeSummary(latest));
            }))
        {
            layout->addWidget(editor);
            return;
        }
        if (kind == 8) vstDetails(layout, index, node);
        else if (kind == 4)
        {
            auto* button = new QPushButton(u"대상 채널 선택"_s);
            layout->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, index, node] {
                QDialog dialog(this);
                dialog.setWindowTitle(u"채널 선택"_s);
                auto* rows = new QVBoxLayout(&dialog);
                rows->addWidget(new QLabel(u"선택 항목이 없으면 전체 채널을 사용합니다."_s));
                QList<QCheckBox*> options;
                for (const auto& name : ui::standardChannels())
                {
                    auto* item = new ui::KeyboardCheckBox(name);
                    item->setChecked(node.value("channels").toArray().contains(QJsonValue(name)));
                    rows->addWidget(item);
                    options.push_back(item);
                }
                auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                rows->addWidget(buttons);
                connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                if (dialog.exec() != QDialog::Accepted) return;
                QJsonArray channels;
                for (auto* option : options)
                    if (option->isChecked()) channels.append(option->text());
                auto updated = node;
                updated["channels"] = channels;
                if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                replace(index, updated);
            });
        }
        else if (kind == 5)
        {
            layout->addWidget(new QLabel(u"행은 대상, 열은 입력입니다. 모두 0인 행은 변경하지 않습니다."_s));
            const auto& channels = ui::standardChannels();
            const int count = static_cast<int>(channels.size());
            auto* matrix = new QTableWidget(count, count);
            matrix->setHorizontalHeaderLabels(channels);
            matrix->setVerticalHeaderLabels(channels);
            matrix->horizontalHeader()->setDefaultSectionSize(88);
            matrix->setMinimumHeight(220);
            layout->addWidget(matrix);
            const auto current = node.value("matrix").toObject();
            for (int row = 0; row < count; ++row)
                for (int column = 0; column < count; ++column)
                {
                    const auto target = channels.at(row);
                    const auto source = channels.at(column);
                    const auto value = current.value(target).toObject().value(source).toDouble();
                    auto* coefficient = number(-100, 100, value);
                    coefficient->setDecimals(6);
                    coefficient->setValue(value);
                    coefficient->setSingleStep(0.01);
                    coefficient->setKeyboardTracking(true);
                    matrix->setCellWidget(row, column, coefficient);
                    connect(coefficient, &QDoubleSpinBox::valueChanged, this, [this, index, target, source](double gain) {
                        auto next = nodes_;
                        auto updated = next.at(index).toObject();
                        auto routing = updated.value("matrix").toObject();
                        auto inputs = routing.value(target).toObject();
                        if (gain != 0) inputs[source] = gain;
                        else inputs.remove(source);
                        if (inputs.isEmpty()) routing.remove(target);
                        else routing[target] = inputs;
                        updated.remove("importedCopy");
                        updated["matrix"] = routing;
                        if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                        next.replace(index, updated);
                        change(next, false, true);
                    });
                }
        }
        else if ((kind == 1 || kind == 3) && !node.contains("text"))
        {
            const auto filters = node.value("filters").toArray();
            const auto editList = [this, index](auto edit, bool rebuild = true, bool continuous = false) {
                auto next = nodes_;
                auto latest = next.at(index).toObject();
                auto filters = latest.value("filters").toArray();
                edit(filters);
                latest["filters"] = filters;
                next.replace(index, latest);
                change(next, rebuild, continuous);
            };
            ResponsePlot* plot = nullptr;
            if (kind == 1)
            {
                plot = new ResponsePlot(node.value("enabled").toBool(true) ? filters : QJsonArray{}, layout->parentWidget());
                layout->addWidget(plot);
            }
            QList<QWidget*> editors;
            const auto add = [editList](double hz, double gain) {
                editList([&](QJsonArray& next) {
                    next.append(QJsonObject{{"enabled", true}, {"type", 5}, {"hz", hz},
                        {"gain", std::clamp(gain, -24.0, 24.0)}, {"q", 1}});
                });
            };
            if (kind == 1 || filters.isEmpty())
            {
                if (plot) plot->pointAdded = add;
                auto* addFilter = new QPushButton(u"필터 추가"_s);
                connect(addFilter, &QPushButton::clicked, this, [add] { add(1000, 0); });
                layout->addWidget(addFilter, 0, Qt::AlignLeft);
            }
            for (int row = 0; row < filters.size(); ++row)
            {
                const auto filter = filters.at(row).toObject();
                auto* actions = new QHBoxLayout;
                auto* enabled = new ui::ToggleSwitch(u"필터 %1 활성화"_s.arg(row + 1));
                enabled->setChecked(filter.value("enabled").toBool(true));
                actions->addWidget(enabled);
                connect(enabled, &QCheckBox::clicked, this, [this, editList, row, enabled, plot](bool on) {
                    editList([&](QJsonArray& next) {
                        auto entry = next.at(row).toObject();
                        entry["enabled"] = on;
                        next.replace(row, entry);
                    }, false);
                    if (plot) QTimer::singleShot(150, enabled, [this] { rebuildNodes(); });
                });
                if (kind == 1)
                    for (const int direction : {-1, 1})
                        tool(actions, direction < 0 ? u"위로"_s : u"아래로"_s, [editList, row, direction] {
                            editList([&](QJsonArray& next) {
                                if (row + direction >= 0 && row + direction < next.size())
                                    next.insert(row + direction, next.takeAt(row));
                            });
                        });
                tool(actions, u"삭제"_s, [editList, row] { editList([&](QJsonArray& next) { next.removeAt(row); }); });
                actions->addStretch();
                layout->addLayout(actions);
                auto* editor = ui::inlineFilter(filter, [editList, row, plot, active = node.value("enabled").toBool(true), owner = layout->parentWidget()](const QJsonObject& edited) {
                    if (owner->isHidden()) return;
                    editList([&](QJsonArray& next) {
                        auto merged = next.at(row).toObject();
                        for (auto field = edited.begin(); field != edited.end(); ++field)
                            if (field.key() != "enabled") merged[field.key()] = field.value();
                        next.replace(row, merged);
                        if (active && plot) plot->setFilters(next);
                    }, false, true);
                });
                layout->addWidget(editor);
                editors.append(editor);
            }
            if (plot) plot->pointMoved = [editors](int row, double hz, double gain) {
                if (row < 0 || row >= editors.size()) return;
                auto* editor = editors.at(row);
                editor->findChild<QDoubleSpinBox*>("freqSpinBox")->setValue(hz);
                auto* gainControl = editor->findChild<QDoubleSpinBox*>("gainSpinBox");
                if (gainControl->isEnabled() && !gainControl->isHidden()) gainControl->setValue(gain);
            };
        }
        else
        {
            if (kind == 7 || kind == 8 || kind == 9)
            {
                auto* selectFile = new QPushButton(kind == 7 ? u"임펄스 응답 파일 선택"_s : u"참조 파일 선택 (초안)"_s);
                layout->addWidget(selectFile);
                connect(selectFile, &QPushButton::clicked, this, [this, index, node, kind] {
                    const auto path = QFileDialog::getOpenFileName(this, u"참조 파일"_s, {},
                        kind == 7 ? "Impulse (*.wav *.flac)" : kind == 8 ? "VST (*.dll)" : "APO (*.txt)");
                    if (path.isEmpty()) return;
                    auto updated = node;
                    const QString command = kind == 7 ? "Convolution: " : kind == 8 ? "VSTPlugin: Library " : "Include: ";
                    updated["referencePath"] = path;
                    updated["text"] = command + path;
                    replace(index, updated);
                });
            }
            if (kind == 9)
            {
                auto* fileEdit = new QPushButton(u"Include 복사본 편집"_s);
                layout->addWidget(fileEdit);
                connect(fileEdit, &QPushButton::clicked, this, [this, index, node] {
                    auto content = node.value("includeDraft").toString();
                    if (!node.contains("includeDraft"))
                    {
                        QFile file(node.value("referencePath").toString());
                        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
                        {
                            QMessageBox::warning(this, "personalAPO", u"먼저 읽을 수 있는 설정 파일을 선택하세요."_s);
                            return;
                        }
                        content = QString::fromUtf8(file.readAll());
                    }
                    bool ok = false;
                    const auto draft = QInputDialog::getMultiLineText(this, u"Include 초안"_s,
                        u"원본 파일은 변경되지 않습니다."_s, content, &ok);
                    if (!ok) return;
                    auto updated = node;
                    updated["includeDraft"] = draft;
                    replace(index, updated);
                });
            }
            auto* edit = new QPushButton(kind >= 10 ? u"텍스트 편집"_s : u"APO 명령어 텍스트 편집 (초안)"_s);
            layout->addWidget(edit);
            connect(edit, &QPushButton::clicked, this, [this, index, node] {
                bool ok = false;
                const auto command = QInputDialog::getMultiLineText(this, u"APO 텍스트"_s, u"명령어 또는 주석"_s,
                    node.value("text").toString(), &ok);
                if (!ok) return;
                auto updated = node;
                updated["text"] = command;
                replace(index, updated);
            });
        }
    }

    QJsonObject presets() const { return data_.value("presets").toObject(); }
    void rebuildDevicePresets()
    {
        const auto selected = draft().value("preset").toString();
        devicePresets_->clear();
        const auto saved = presets();
        for (auto it = saved.begin(); it != saved.end(); ++it)
        {
            devicePresets_->addItem(it.key());
            if (it.value().toObject().value("favorite").toBool())
            {
                auto font = devicePresets_->font();
                font.setBold(true);
                devicePresets_->setItemData(devicePresets_->count() - 1, font, Qt::FontRole);
            }
        }
        devicePresets_->addItem(u"+ 프리셋 추가"_s, true);
        devicePresets_->setPlaceholderText(u"프리셋 선택"_s);
        devicePresets_->setCurrentIndex(selected.isEmpty() ? -1 : devicePresets_->findText(selected));
    }

    void rebuildPresets()
    {
        rebuildDevicePresets();
        programs_->refresh();
    }

    QString currentPreset() const
    {
        return devicePresets_->currentData().toBool() ? QString{} : devicePresets_->currentText();
    }

    void storePresets(const QJsonObject& all)
    {
        data_["presets"] = all;
        save();
        rebuildPresets();
    }

    QString newPresetName(const QString& initial = {})
    {
        bool ok = false;
        const auto name = clipName(QInputDialog::getText(this, u"프리셋 저장"_s, u"프리셋 이름"_s,
            QLineEdit::Normal, initial, &ok).trimmed());
        if (!ok || name.isEmpty()) return {};
        if (presets().contains(name))
        {
            QMessageBox::information(this, "personalAPO", u"이미 사용 중인 프리셋 이름입니다."_s);
            return {};
        }
        return name;
    }

    void createPreset(const QJsonArray& nodes)
    {
        const auto name = newPresetName();
        if (name.isEmpty()) return;
        auto all = presets();
        all[name] = QJsonObject{{"nodes", nodes}, {"favorite", false}};
        if (!key_.isEmpty() && pages_->currentIndex() == 0)
        {
            auto devices = data_.value("devices").toObject();
            auto entry = draft();
            entry["preset"] = name;
            devices[key_] = entry;
            data_["devices"] = devices;
        }
        storePresets(all);
        if (pages_->currentIndex() == 0) queueApply();
    }

    void switchPreset(const QString& name)
    {
        if (key_.isEmpty() || name == draft().value("preset").toString()) return;
        auto editable = [](QJsonArray nodes) {
            for (int i = 0; i < nodes.size(); ++i)
            {
                auto node = nodes.at(i).toObject();
                node.remove("expanded");
                nodes.replace(i, node);
            }
            return nodes;
        };
        const auto before = draft().value("preset").toString();
        const auto stored = presets().value(before).toObject().value("nodes").toArray();
        if (!nodes_.isEmpty() && editable(nodes_) != editable(stored))
        {
            const auto choice = QMessageBox::question(this, "personalAPO",
                u"초안을 변경했습니다. 새 프리셋으로 저장한 뒤 전환할까요?"_s,
                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
            if (choice == QMessageBox::Cancel) return;
            if (choice == QMessageBox::Save)
            {
                createPreset(nodes_);
                if (draft().value("preset").toString() == before) return;
            }
        }
        loadPreset(name);
    }

    void loadPreset(const QString& name)
    {
        if (key_.isEmpty() || name.isEmpty() || !presets().contains(name)) return;
        change(presets().value(name).toObject().value("nodes").toArray());
        updateDraft("preset", name);
    }

    void updatePresetReferences(const QString& old, const QString& replacement)
    {
        auto devices = data_.value("devices").toObject();
        for (auto it = devices.begin(); it != devices.end(); ++it)
        {
            auto device = it.value().toObject();
            if (device.value("preset").toString() == old) device["preset"] = replacement;
            auto apps = device.value("apps").toObject();
            for (auto app = apps.begin(); app != apps.end(); ++app)
                if (app.value().toString() == old) app.value() = replacement;
            device["apps"] = apps;
            it.value() = device;
        }
        data_["devices"] = devices;
        auto live = data_.value("liveConfig").toObject();
        if (!live.isEmpty())
        {
            auto applied = live.value("devices").toObject();
            for (auto it = applied.begin(); it != applied.end(); ++it)
                if (it.value().toString() == old) it.value() = replacement;
            live["devices"] = applied;
            data_["liveConfig"] = live;
        }
    }

    void addPresetActions(QMenu* menu)
    {
        menu->addAction(u"이름 변경"_s, this, [this] {
            const auto old = currentPreset();
            if (old.isEmpty()) return;
            const auto next = newPresetName(old);
            if (next.isEmpty()) return;
            auto all = presets();
            all[next] = all.take(old);
            updatePresetReferences(old, next);
            storePresets(all);
        });
        menu->addAction(u"복제"_s, this, [this] {
            const auto old = currentPreset();
            if (old.isEmpty()) return;
            const auto name = newPresetName(old + u" 복사본"_s);
            if (name.isEmpty()) return;
            auto all = presets();
            all[name] = all.value(old);
            storePresets(all);
        });
        menu->addAction(u"즐겨찾기"_s, this, [this] {
            const auto name = currentPreset();
            if (name.isEmpty()) return;
            auto all = presets();
            auto preset = all.value(name).toObject();
            preset["favorite"] = !preset.value("favorite").toBool();
            all[name] = preset;
            storePresets(all);
        });
        menu->addAction(u"삭제"_s, this, [this] {
            const auto name = currentPreset();
            if (name.isEmpty() || QMessageBox::question(this, "personalAPO", u"선택한 프리셋을 삭제할까요?"_s) != QMessageBox::Yes)
                return;
            auto all = presets();
            all.remove(name);
            updatePresetReferences(name, {});
            storePresets(all);
        });
        menu->addSeparator();
        menu->addAction(u"가져오기"_s, this, [this] {
            const auto path = QFileDialog::getOpenFileName(this, u"프리셋 가져오기"_s, {}, "APO / personalAPO (*.txt *.json)");
            if (path.isEmpty()) return;
            const auto preset = readImportedPreset(path);
            if (preset.isEmpty())
            {
                QMessageBox::warning(this, "personalAPO", u"지원하지 않는 프리셋 파일입니다."_s);
                return;
            }
            const auto name = newPresetName(QFileInfo(path).completeBaseName());
            if (name.isEmpty()) return;
            auto all = presets();
            all[name] = preset;
            storePresets(all);
        });
        menu->addAction(u"내장 프리셋 복원…"_s, this, [this] {
            const auto builtin = ui::builtinPresets();
            bool ok = false;
            const auto chosen = QInputDialog::getItem(this, u"내장 프리셋 복원"_s, u"복원할 프리셋"_s,
                builtin.keys(), 0, false, &ok);
            if (!ok || chosen.isEmpty()) return;
            auto saved = presets();
            const auto name = saved.contains(chosen) ? newPresetName(chosen + u" 원본"_s) : chosen;
            if (name.isEmpty()) return;
            saved[name] = builtin.value(chosen);
            storePresets(saved);
        });
        menu->addAction(u"내보내기"_s, this, [this] {
            const auto name = currentPreset();
            if (name.isEmpty()) return;
            const auto path = QFileDialog::getSaveFileName(this, u"프리셋 내보내기"_s, {}, "personalAPO (*.json)");
            if (!path.isEmpty() && (QFileInfo(path).suffix().compare("json", Qt::CaseInsensitive) != 0 ||
                !writeJson(path, {{"version", 1}, {"name", name}, {"preset", presets().value(name)}})))
                QMessageBox::warning(this, "personalAPO", u"프리셋을 내보내지 못했습니다."_s);
        });
    }

    QString backupDirectory() const { return QFileInfo(documentPath_).absolutePath() + "/config-backups"; }

    void restoreOriginal()
    {
        if (applyInFlight_ || !pendingApplies_.isEmpty())
        {
            QMessageBox::warning(this, "personalAPO", u"설정 적용이 끝난 뒤 다시 복원하세요."_s);
            return;
        }
        const auto live = data_.value("liveConfig").toObject();
        const auto path = ui::installedConfigPath();
        const auto originalHash = live.value("originalHash").toString().toLatin1();
        const auto expected = live.value("hash").toString().toLatin1();
        const auto fail = [this](const QString& message) { QMessageBox::warning(this, "personalAPO", message); };
        if (!writable_ || path.isEmpty() || live.value("path").toString() != path || originalHash.size() != 64 ||
            QByteArray::fromHex(originalHash).toHex() != originalHash || expected.size() != 64)
        {
            fail(u"이 UI가 처음 적용할 때 보관한 원본을 확인할 수 없습니다."_s);
            return;
        }
        const auto original = ui::readConfig(backupDirectory() + '/' + QString::fromLatin1(originalHash) + ".txt");
        const auto current = ui::readConfig(path);
        if (!original.error.isEmpty() || !current.error.isEmpty() || ui::configHash(original.bytes) != originalHash ||
            ui::configHash(current.bytes) != expected)
        {
            fail(u"원본 백업 또는 현재 설정의 내용이 달라 복원을 중단했습니다."_s);
            return;
        }
        if (QMessageBox::question(this, "personalAPO", u"personalAPO가 처음 적용하기 전 설정으로 복원할까요?"_s,
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        if (ui::installedConfigPath() != path) { fail(u"설정 경로가 변경되었습니다."_s); return; }
        const auto result = ui::replaceConfig(path, backupDirectory(), current.bytes, original.bytes, true, originalHash);
        if (!result.isEmpty()) { fail(result); return; }
        data_.remove("liveConfig");
        save();
        updateLiveControls();
    }

    void createSettingsPage()
    {
        auto* area = new QScrollArea;
        area->setWidgetResizable(true);
        auto* page = new QWidget;
        auto* layout = new QVBoxLayout(page);
        layout->addWidget(heading(u"환경 설정"_s));
        auto* options = new QFormLayout;
        theme_ = new QComboBox;
        theme_->addItems({"Light", "Dark"});
        options->addRow(u"테마"_s, theme_);
        auto* startup = new ui::ToggleSwitch;
        startup->setAccessibleName(u"Windows 로그인 시 Manager 실행"_s);
#ifdef PERSONAL_APO_INTEGRATED
        auto* startupSettings = new QSettings(startupRegistry, QSettings::NativeFormat, startup);
        startup->setChecked(startupSettings->contains(startupKey));
        connect(startup, &QCheckBox::clicked, this, [this, startup, startupSettings](bool enabled) {
            if (enabled) startupSettings->setValue(startupKey, startupCommand());
            else startupSettings->remove(startupKey);
            startupSettings->sync();
            if (startupSettings->status() != QSettings::NoError ||
                startupSettings->contains(startupKey) != enabled)
            {
                startup->setChecked(startupSettings->contains(startupKey));
                QMessageBox::warning(this, "personalAPO", u"시작 프로그램 설정을 저장하지 못했습니다."_s);
            }
        });
#else
        startup->setEnabled(false);
#endif
        startup->setAccessibleName(u"Windows 로그인 시 personalAPO 백그라운드 실행"_s);
        options->addRow(u"Windows 로그인 시 백그라운드 실행"_s, startup);
        auto* confirmClose = new ui::ToggleSwitch;
        confirmClose->setAccessibleName(u"편집 창을 닫을 때 확인"_s);
        confirmClose->setChecked(data_.value("confirmClose").toBool());
        connect(confirmClose, &QCheckBox::clicked, this, [this](bool enabled) {
            data_["confirmClose"] = enabled;
            save();
        });
        options->addRow(u"편집 창을 닫을 때 확인"_s, confirmClose);
        auto* alerts = new ui::ToggleSwitch(u"준비 중"_s);
        alerts->setEnabled(false);
        options->addRow(u"복구 알림 설정"_s, alerts);
        dryRun_ = new ui::ToggleSwitch(u"자동 복구 검증 (Dry-run)"_s);
        dryRun_->setToolTip(u"복구 조건만 검증합니다. 실제 자동 복구는 준비 중입니다."_s);
        options->addRow(u"자동 복구"_s, dryRun_);
        connect(dryRun_, &QCheckBox::clicked, this, [this](bool enabled) {
            const auto reply = requestManager(enabled ? manager::EnableDryRun : manager::DisableDryRun);
            syncDryRun();
            if (reply == manager::Unavailable)
                QMessageBox::warning(this, "personalAPO", u"Manager에 연결할 수 없거나 설정을 저장하지 못했습니다."_s);
        });
        auto* path = new QLabel(QDir::toNativeSeparators(documentPath_));
        path->setWordWrap(true);
        path->setTextInteractionFlags(Qt::TextSelectableByMouse);
        options->addRow(u"초안 저장 경로"_s, path);
        options->addRow(u"버전"_s, new QLabel(u"Phase 4-3 · Equalizer APO 기반 1.4.2"_s));
        auto* installedPath = new QLabel(ui::installedConfigPath().isEmpty() ? u"확인되지 않음"_s : ui::installedConfigPath());
        installedPath->setWordWrap(true);
        installedPath->setTextInteractionFlags(Qt::TextSelectableByMouse);
        options->addRow(u"APO 설정 경로"_s, installedPath);
        auto* backup = new QPushButton(u"첫 적용 전 원본 복원"_s);
        connect(backup, &QPushButton::clicked, this, [this] { restoreOriginal(); });
        options->addRow(u"APO 설정 백업 및 복원"_s, backup);
        layout->addLayout(options);
        auto* toggle = new QToolButton;
        toggle->setText(u"Manager 진단"_s);
        toggle->setCheckable(true);
        toggle->setFocusPolicy(Qt::StrongFocus);
        toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        toggle->setIcon(ui::glyph(ui::Glyph::expand));
        layout->addWidget(toggle, 0, Qt::AlignLeft);
        auto* diagnosticPanel = new QWidget;
        auto* diagnosticLayout = new QVBoxLayout(diagnosticPanel);
        diagnosticLayout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(diagnosticPanel);
        diagnosticPanel->hide();
        layout->addStretch();
        connect(toggle, &QToolButton::toggled, diagnosticPanel, [toggle, diagnosticPanel](bool shown) {
            diagnosticPanel->setVisible(shown);
            toggle->setIcon(ui::glyph(shown ? ui::Glyph::collapse : ui::Glyph::expand));
        });
        diagnostics_ = new QPlainTextEdit;
        diagnostics_->setReadOnly(true);
        diagnostics_->setMinimumHeight(210);
        diagnosticLayout->addWidget(diagnostics_);
        auto* actions = new QHBoxLayout;
        tool(actions, u"상태 다시 읽기"_s, [this] { refreshDevices(); });
        tool(actions, u"진단 정보 복사"_s, [this] { QApplication::clipboard()->setText(diagnostics_->toPlainText()); });
        tool(actions, u"이전 백업 정리"_s, [this] {
            if (QMessageBox::question(this, "personalAPO", u"최초 원본과 최신 일반 백업 5개를 보존하고 이전 백업을 정리할까요?"_s,
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
            const auto hash = data_.value("liveConfig").toObject().value("originalHash")
                .toString(data_.value("lastBackupOriginal").toString());
            const auto error = ui::cleanConfigBackups(backupDirectory(), hash.toLatin1());
            if (error.isEmpty()) statusBar()->showMessage(u"이전 백업 정리 완료"_s, 4000);
            else QMessageBox::warning(this, "personalAPO", error);
        });
        actions->addStretch();
        diagnosticLayout->addLayout(actions);
        area->setWidget(page);
        pages_->addWidget(area);
        connect(theme_, &QComboBox::activated, this, [this](int index) {
            dark_ = index == 1;
            data_["theme"] = dark_ ? "Dark" : "Light";
            ui::applyTheme(*this, dark_);
            save();
        });
    }

    QJsonObject data_;
    QString documentPath_, snapshotPath_, preferred_, key_;
    ManagerSnapshot snapshot_;
    QFileSystemWatcher watcher_;
    QJsonArray nodes_;
    QList<QJsonArray> undo_, redo_;
    bool dark_{}, writable_{}, pendingRefresh_{};
    QStackedWidget* pages_{};
    QListWidget *outputs_{}, *inputs_{};
    ui::Programs* programs_{};
    QLabel *title_{}, *registration_{};
    QWidget* detailControls_{};
    QLabel* liveStatus_{};
    QCheckBox* dryRun_{};
    QTimer applyTimer_, backupIdle_;
    unsigned backupGeneration_{};
    std::optional<unsigned> backedGeneration_;
    bool gestureUndo_{};
    QHash<QString, QPair<bool, bool>> pendingApplies_;
    bool applyInFlight_{}, closeAfterApply_{};
    QString writingDevice_;
    bool writingEnabled_{};
    QHash<QString, QString> liveErrors_;
    QHash<QString, QToolButton*> powerButtons_;
    QVBoxLayout* details_{};
    NodePanel* nodePanel_{};
    QComboBox *devicePresets_{}, *theme_{};
    QPlainTextEdit* diagnostics_{};
};
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
#ifndef PERSONAL_APO_INTEGRATED
    QApplication::setStyle("Fusion");
    ui::setSystemFont();
    app.setWindowIcon(QIcon(":/theme/app.png"));
#endif
    const auto directory = dataDirectory();
    if (directory.startsWith('/') || !QDir().mkpath(directory + "/Manager")) return 1;
#ifdef PERSONAL_APO_INTEGRATED
    app.setQuitOnLastWindowClosed(false);
    const auto request = app.arguments().value(1);
    const auto serverName = QStringLiteral("personalAPO.integrated.") + QString::number(qHash(directory.toLower()));
    QLockFile lock(directory + "/ui.lock");
    if (!lock.tryLock())
    {
        if (request == "--background") return 0;
        QLocalSocket socket;
        socket.connectToServer(serverName);
        if (!socket.waitForConnected(600))
        {
            QMessageBox::warning(nullptr, "personalAPO", u"이미 실행 중인 구버전 UI를 종료한 뒤 다시 시작하세요."_s);
            return 1;
        }
        socket.write((request + '\n').toUtf8());
        if (socket.bytesToWrite()) socket.waitForBytesWritten(600);
        return 0;
    }
    QPointer<Window> window;
    bool quitting = false;
    bool uiInitialized = false;
    const auto show = [&](const QString& action) {
        if (quitting || action == "--background") return;
        if (!window)
        {
            if (!uiInitialized)
            {
                QApplication::setStyle("Fusion");
                ui::setSystemFont();
                app.setWindowIcon(QIcon(":/theme/app.png"));
                uiInitialized = true;
            }
            window = new Window(directory, {});
            window->setAttribute(Qt::WA_DeleteOnClose);
            QObject::connect(window, &QObject::destroyed, &app, [&] { if (quitting) app.quit(); });
        }
        window->activate(action);
    };
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 1;
    const auto publish = [&](const manager::AudioStatus& status, const std::vector<manager::Target>& targets,
                             const std::wstring& details, const std::deque<std::wstring>& log) {
        ManagerSnapshot next;
        next.ready = true;
        next.registrationReady = status.registration == manager::Registration::present;
        next.deviceReadIncomplete = !status.outputs.complete || !status.inputs.complete;
        next.status = QString::fromStdWString(details);
        for (const auto& line : log) next.status += '\n' + QString::fromStdWString(line);
        const auto append = [&](const manager::EndpointList& list, manager::Direction direction) {
            if (!list.complete) return;
            for (const auto& endpoint : list.active)
            {
                const auto prefix = direction == manager::Direction::input ? "I:" : "O:";
                const auto slot = endpoint.apoBinding == manager::Presence::found ? u"연결 확인"_s :
                    endpoint.apoBinding == manager::Presence::missing ? u"연결 없음"_s : u"조회 불가"_s;
                next.devices.push_back({prefix + QString::fromStdWString(endpoint.id),
                    QString::fromStdWString(endpoint.name), slot, list.defaultId && *list.defaultId == endpoint.id,
                    std::find(targets.begin(), targets.end(), manager::Target{direction, endpoint.id}) != targets.end(),
                    QString::fromStdWString(endpoint.guid)});
            }
        };
        append(status.outputs, manager::Direction::output);
        append(status.inputs, manager::Direction::input);
        {
            const std::lock_guard guard(managerSnapshotLock);
            if (managerSnapshot.ready && managerSnapshot.devices == next.devices && managerSnapshot.status == next.status &&
                managerSnapshot.registrationReady == next.registrationReady &&
                managerSnapshot.deviceReadIncomplete == next.deviceReadIncomplete) return;
            managerSnapshot = std::move(next);
        }
        if (window) QTimer::singleShot(0, window, [editor = window] { if (editor) editor->onManagerChanged(); });
    };
    if (!manager::startIntegrated(publish,
            [&](const std::wstring& value) { QTimer::singleShot(0, &app, [&, value] { show(QString::fromStdWString(value)); }); },
            [&] {
                QTimer::singleShot(0, &app, [&] {
                    quitting = true;
                    if (window) window->closeForExit();
                    else app.quit();
                });
            }))
    {
        CoUninitialize();
        QMessageBox::warning(nullptr, "personalAPO", u"장치 감지를 시작하지 못했습니다. 실행 중인 구버전 Manager가 있으면 트레이에서 종료하세요."_s);
        return 1;
    }
    migrateStartup();
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(serverName))
    {
        manager::stopIntegrated();
        CoUninitialize();
        return 1;
    }
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&] {
        while (auto* socket = server.nextPendingConnection())
        {
            const auto process = [socket, &show] {
                if (socket->bytesAvailable() > 8192) socket->abort();
                else if (socket->canReadLine())
                {
                    show(QString::fromUtf8(socket->readLine()).trimmed());
                    socket->disconnectFromServer();
                }
            };
            QObject::connect(socket, &QLocalSocket::readyRead, socket, process);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(1000, socket, [socket] { socket->abort(); });
            process();
        }
    });
    show(request);
    const auto result = app.exec();
    delete window.data();
    manager::stopIntegrated();
    CoUninitialize();
    return result;
#else
    DWORD session{};
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const auto instance = QString("personalAPO.ui.%1.%2").arg(session).arg(qHash(directory));
    const auto request = app.arguments().value(1);
    QLockFile lock(directory + "/ui.lock");
    if (!lock.tryLock())
    {
        QLocalSocket socket;
        socket.connectToServer(instance);
        if (!socket.waitForConnected(600)) return 1;
        socket.write((request + '\n').toUtf8());
        socket.flush();
        socket.waitForBytesWritten(600);
        return 0;
    }

    Window window(directory, directory + "/Manager/status-" + QString::number(session) + ".txt");
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(instance)) return 1;
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
        while (auto* socket = server.nextPendingConnection())
        {
            auto process = [socket, &window] {
                if (socket->bytesAvailable() > 8192) socket->abort();
                else if (socket->canReadLine())
                {
                    window.activate(QString::fromUtf8(socket->readLine()).trimmed());
                    socket->disconnectFromServer();
                }
            };
            QObject::connect(socket, &QLocalSocket::readyRead, &window, process);
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            QTimer::singleShot(1000, socket, [socket] { socket->abort(); });
            process();
        }
    });
    window.activate(request);
    return app.exec();
#endif
}
