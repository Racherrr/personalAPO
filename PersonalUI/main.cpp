#include "ResponsePlot.h"
#include "ApoConfig.h"
#include "Theme.h"
#include "Programs.h"
#include "NodeHelp.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCloseEvent>
#include <QSettings>
#include <QSlider>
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
#include <QSaveFile>
#include <QScrollArea>
#include <QTableWidget>
#include <QHeaderView>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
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
#endif
#include <functional>
#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
const QStringList kinds{u"프리앰프"_s, u"파라메트릭 EQ"_s, u"그래픽 EQ"_s, u"개별 필터"_s,
    u"채널 선택"_s, u"채널 복사 및 믹싱"_s, u"지연"_s, u"컨볼루션"_s, u"VST 플러그인"_s,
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
};

struct ManagerSnapshot
{
    QVector<Endpoint> devices;
    QString status;
    bool ready{};
};

ManagerSnapshot readManager(const QString& path)
{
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
        else if (line.startsWith("S\t")) state.status += line.mid(2) + '\n';
    }
    state.ready = true;
    return state;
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
        while (to < layout()->count() - 1 &&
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
        setWindowTitle("personalAPO");
        resize(900, 640);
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
        setCentralWidget(central);
        statusBar()->setSizeGripEnabled(false);
        dark_ = data_.value("theme").toString() == "Dark";
        theme_->setCurrentIndex(dark_ ? 1 : 0);
        ui::applyTheme(*this, dark_);
        watcher_.addPath(QFileInfo(snapshotPath_).absolutePath());
        if (QFile::exists(snapshotPath_)) watcher_.addPath(snapshotPath_);
        const auto onSnapshot = [this] {
            if (QApplication::activeModalWidget()) pendingRefresh_ = true;
            else refreshDevices();
        };
        connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, onSnapshot);
        connect(&watcher_, &QFileSystemWatcher::fileChanged, this, onSnapshot);
        connect(qApp, &QApplication::focusChanged, this, [this] {
            if (pendingRefresh_)
                QTimer::singleShot(0, this, [this] {
                    if (pendingRefresh_ && !QApplication::activeModalWidget()) refreshDevices();
                });
        });
        refreshDevices();
        rebuildPresets();
        if (!writable_) QMessageBox::warning(this, "personalAPO", u"초안 저장 파일을 읽을 수 없어 덮어쓰기를 차단했습니다."_s);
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
    void closeEvent(QCloseEvent* event) override
    {
        if (data_.value("confirmClose").toBool() &&
            QMessageBox::question(this, "personalAPO", u"편집 창을 닫을까요? Manager는 계속 실행됩니다."_s) != QMessageBox::Yes)
            event->ignore();
        else
        {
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
        lists->setContentsMargins(10, 14, 10, 14);
        lists->setSpacing(8);
        outputs_ = new QListWidget;
        inputs_ = new QListWidget;
        for (auto* list : {outputs_, inputs_})
        {
            list->setObjectName("devices");
            list->setIconSize(QSize(18, 18));
            list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        }
        lists->addWidget(heading(u"출력 장치"_s));
        lists->addWidget(outputs_);
        lists->addSpacing(6);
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
        auto* actions = new QHBoxLayout;
        live_ = new ui::KeyboardCheckBox(u"음향 처리"_s);
        live_->setProperty("liveToggle", true);
        actions->addWidget(live_);
        connect(live_, &QCheckBox::clicked, this, [this](bool enabled) { applyLive(enabled); });
        apply_ = new QPushButton(u"설정 적용"_s);
        actions->addWidget(apply_);
        connect(apply_, &QPushButton::clicked, this, [this] { applyLive(true); });
        install_ = new QPushButton(u"APO 설치…"_s);
        remove_ = new QPushButton(u"APO 제거…"_s);
        for (auto* button : {install_, remove_})
        {
            actions->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this] { openDeviceSelector(); });
        }
        actions->addStretch();
        controls->addLayout(actions);

        auto* presetRow = new QHBoxLayout;
        devicePresets_ = new QComboBox;
        presetRow->addWidget(new QLabel(u"장치 프리셋"_s));
        presetRow->addWidget(devicePresets_, 1);
        auto* presetActions = new QToolButton;
        presetActions->setText(u"프리셋 작업"_s);
        presetActions->setPopupMode(QToolButton::InstantPopup);
        auto* presetMenu = new QMenu(presetActions);
        presetActions->setMenu(presetMenu);
        presetMenu->addAction(u"초안으로 불러오기"_s, this, [this] { loadPreset(devicePresets_->currentText()); });
        presetMenu->addAction(u"불러와 설정 적용…"_s, this, [this] {
            const auto name = devicePresets_->currentText();
            if (!presets().contains(name)) return;
            loadPreset(name);
            applyLive(true);
        });
        auto* savePreset = new QToolButton;
        savePreset->setText(u"저장"_s);
        savePreset->setIcon(style()->standardIcon(QStyle::SP_DialogSaveButton));
        savePreset->setAccessibleName(u"새 프리셋으로 저장"_s);
        connect(savePreset, &QToolButton::clicked, this, [this] { createPreset(nodes_); });
        presetRow->addWidget(savePreset);
        addPresetActions(presetMenu);
        presetMenu->addAction(u"선택 프리셋 덮어쓰기"_s, this, [this] {
            const auto name = devicePresets_->currentText();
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
        editMenu->addAction(u"APO 텍스트 가져오기"_s, this, [this] { importApo(); });
        auto* add = new QToolButton;
        add->setText(u"+ 노드 추가"_s);
        add->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(add);
        for (int i = 0; i < kinds.size(); ++i)
            menu->addAction(kinds[i], this, [this, i] {
                auto next = nodes_;
                QJsonObject node{{"kind", i}, {"name", kinds[i]}, {"enabled", true}};
                if (i == 2) node["points"] = QJsonArray{};
                if (i == 4) node["channels"] = QJsonArray{};
                if (i == 5) node["matrix"] = QJsonObject{};
                if (i == 6) node["delayMs"] = 0;
                next.append(node);
                change(next);
            });
        add->setMenu(menu);
        toolbar->addWidget(new QLabel(u"노드 초안"_s));
        toolbar->addStretch();
        toolbar->addWidget(otherActions);
        editor->addLayout(toolbar);
        auto* note = new QLabel(u"초안 편집 · 설정 적용을 눌러 지원 노드를 반영"_s);
        editor->addWidget(note);
        nodePanel_ = new NodePanel;
        auto* nodeStack = new QVBoxLayout(nodePanel_);
        nodeStack->setContentsMargins(0, 0, 0, 0);
        nodeStack->setSpacing(8);
        nodePanel_->moved = [this](int from, int to) { moveNode(from, to); };
        editor->addWidget(nodePanel_);
        editor->addWidget(add, 0, Qt::AlignLeft);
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

    void refreshDevices()
    {
        pendingRefresh_ = false;
        if (!watcher_.files().contains(snapshotPath_) && QFile::exists(snapshotPath_))
            watcher_.addPath(snapshotPath_);
        snapshot_ = readManager(snapshotPath_);
        const QSignalBlocker outputBlock(outputs_), inputBlock(inputs_);
        outputs_->clear();
        inputs_->clear();
        QListWidgetItem* choice = nullptr;
        QListWidgetItem* first = nullptr;
        for (const auto& device : snapshot_.devices)
        {
            auto* item = new QListWidgetItem(device.name + (device.isDefault ? u" · 기본"_s : QString{}),
                device.key.startsWith("O:") ? outputs_ : inputs_);
            item->setIcon(ui::glyph(device.key.startsWith("O:") ? ui::Glyph::speaker : ui::Glyph::mic));
            item->setData(Qt::UserRole, device.key);
            item->setToolTip(device.name + '\n' + device.key.mid(2));
            if (!first) first = item;
            if (device.key == preferred_) choice = item;
        }
        for (auto* list : {outputs_, inputs_})
        {
            int height = 2 * list->frameWidth();
            for (int row = 0; row < list->count(); ++row) height += list->sizeHintForRow(row);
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

    void openDeviceSelector()
    {
#ifdef Q_OS_WIN
        const auto path = ui::installedSelectorPath();
        if (path.isEmpty()) return;
        if (QMessageBox::question(this, "personalAPO",
                u"설치된 Equalizer APO Device Selector를 여시겠습니까? 장치 변경 및 서비스 재시작 여부는 Device Selector에서 확인하세요."_s,
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
        if (path != ui::installedSelectorPath()) return;
        const auto executable = QDir::toNativeSeparators(path).toStdWString();
        SHELLEXECUTEINFOW open{};
        open.cbSize = sizeof(open);
        open.fMask = SEE_MASK_FLAG_NO_UI;
        open.hwnd = reinterpret_cast<HWND>(winId());
        open.lpVerb = L"open";
        open.lpFile = executable.c_str();
        open.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&open))
            QMessageBox::information(this, "personalAPO", GetLastError() == ERROR_CANCELLED
                ? u"장치 관리가 취소되었습니다."_s : u"Device Selector를 열 수 없습니다."_s);
#endif
    }

    void updateLiveControls()
    {
        const auto path = ui::installedConfigPath();
        const auto live = data_.value("liveConfig").toObject();
        const auto devices = live.value("devices").toObject();
        const auto selected = std::find_if(snapshot_.devices.cbegin(), snapshot_.devices.cend(), [this](const Endpoint& endpoint) {
            return endpoint.key == key_;
        });
        const bool eligible = selected != snapshot_.devices.cend() && !selected->guid.isEmpty() &&
            selected->slot == u"연결 확인"_s && !path.isEmpty() && writable_;
        const bool selector = selected != snapshot_.devices.cend() && !ui::installedSelectorPath().isEmpty();
        install_->setEnabled(selector && selected->slot == u"연결 없음"_s);
        remove_->setEnabled(selector && selected->slot == u"연결 확인"_s);
        live_->setEnabled(eligible);
        apply_->setEnabled(eligible);
        const QSignalBlocker blocker(live_);
        live_->setChecked(live.value("path").toString() == path && devices.contains(key_));
    }

    void applyLive(bool enabled)
    {
        const auto fail = [this](const QString& reason) {
            QMessageBox::warning(this, "personalAPO", reason);
            updateLiveControls();
        };
        const auto path = ui::installedConfigPath();
        auto live = data_.value("liveConfig").toObject();
        if (path.isEmpty() || !writable_ ||
            (!live.isEmpty() && live.value("path").toString() != path))
        {
            fail(u"설치된 로컬 설정 경로를 확인할 수 없거나 이전 설정 경로와 다릅니다."_s);
            return;
        }
        const auto available = [&](const ManagerSnapshot& snapshot, const QString& id) {
            const auto selected = std::find_if(snapshot.devices.cbegin(), snapshot.devices.cend(),
                [&](const Endpoint& device) { return device.key == id; });
            if (selected == snapshot.devices.cend() || selected->slot != u"연결 확인"_s ||
                selected->guid.isEmpty()) return QString{};
            const auto matches = std::count_if(snapshot.devices.cbegin(), snapshot.devices.cend(),
                [&](const Endpoint& device) { return device.guid.compare(selected->guid, Qt::CaseInsensitive) == 0; });
            return matches == 1 ? selected->guid : QString{};
        };
        const auto id = key_;
        const auto guid = available(readManager(snapshotPath_), id);
        const auto current = ui::readConfig(path);
        if (!current.error.isEmpty()) { fail(current.error); return; }
        auto applied = live.value("devices").toObject();
        if (!enabled && !applied.contains(id)) { updateLiveControls(); return; }
        const auto result = ui::prepareConfig(current.bytes, live.value("hash").toString().toLatin1(), guid, nodes_, enabled);
        if (!result.error.isEmpty()) { fail(result.error); return; }
        if (QMessageBox::question(this, "personalAPO",
                u"원본을 백업하고 이 장치의 personalAPO 설정을 %1할까요?\n%2"_s
                    .arg(enabled ? u"적용"_s : u"해제"_s, QDir::toNativeSeparators(path)),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        {
            updateLiveControls();
            return;
        }
        if (ui::installedConfigPath() != path || available(readManager(snapshotPath_), id) != guid)
        {
            fail(u"설정 경로 또는 장치 상태가 변경되었습니다."_s);
            return;
        }
        const auto error = ui::replaceConfig(path, QFileInfo(documentPath_).absolutePath() + "/config-backups",
            current.bytes, result.bytes);
        if (!error.isEmpty()) { fail(error); return; }
        if (enabled) applied[id] = draft().value("preset").toString();
        else applied.remove(id);
        data_["liveConfig"] = QJsonObject{{"path", path}, {"hash", QString::fromLatin1(ui::configHash(result.bytes))},
            {"devices", applied}, {"originalHash", live.isEmpty()
                ? QString::fromLatin1(ui::configHash(current.bytes)) : live.value("originalHash").toString()}};
        if (!save())
        {
            const auto rollback = ui::replaceConfig(path, backupDirectory(), result.bytes, current.bytes);
            if (live.isEmpty()) data_.remove("liveConfig");
            else data_["liveConfig"] = live;
            fail(rollback.isEmpty() ? u"관리 정보 저장 실패로 이전 설정을 복원했습니다."_s :
                u"관리 정보 저장 및 설정 복원에 실패했습니다. 백업을 확인하십시오."_s);
            return;
        }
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
        entry[field] = value;
        devices[key_] = entry;
        data_["devices"] = devices;
        save();
    }

    void change(const QJsonArray& next)
    {
        if (key_.isEmpty() || next == nodes_) return;
        if (undo_.size() == 50) undo_.removeFirst();
        undo_.append(nodes_);
        redo_.clear();
        nodes_ = next;
        updateDraft("nodes", nodes_);
        rebuildNodes();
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
        next.append(doc.object());
        change(next);
    }

    void importApo()
    {
        const auto path = QFileDialog::getOpenFileName(this, u"APO 설정 복사본 가져오기"_s, {}, "APO (*.txt);;*");
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024)
        {
            QMessageBox::warning(this, "personalAPO", u"설정을 열 수 없습니다. (최대 2 MiB)"_s);
            return;
        }
        const auto bytes = file.readAll();
        auto next = nodes_;
        next.append(QJsonObject{{"kind", 11}, {"name", QFileInfo(path).fileName()}, {"enabled", true},
            {"sourcePath", path}, {"sourceBytes", QString::fromLatin1(bytes.toBase64())},
            {"text", QString::fromUtf8(bytes)}});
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
            auto* enabled = new ui::KeyboardCheckBox;
            enabled->setProperty("nodeControl", true);
            enabled->setChecked(node.value("enabled").toBool(true));
            enabled->setAccessibleName(u"노드 활성 상태"_s);
            header->addWidget(enabled);
            const auto title = node.value("name").toString(kinds.value(kind, kinds.last()));
            auto* name = new QLabel(title);
            name->setTextFormat(Qt::PlainText);
            header->addWidget(name);
            auto* help = new QToolButton;
            help->setText(u"ⓘ"_s);
            help->setAccessibleName(u"노드 도움말"_s);
            help->setToolTip(ui::nodeHelp(kind));
            header->addWidget(help);
            connect(help, &QToolButton::clicked, this, [this, title, kind] {
                QMessageBox::information(this, title, ui::nodeHelp(kind));
            });
            QString summary = node.value("text").toString().section(u'\n', 0, 0).left(55);
            if (kind == 0) summary = QString::number(node.value("gain").toDouble(), 'f', 1) + " dB";
            if (kind == 1) summary = u"필터 %1개"_s.arg(node.value("filters").toArray().size());
            auto* value = new QLabel(summary);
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
                auto updated = node;
                updated["expanded"] = !expanded;
                nodes_.replace(i, updated);
                updateDraft("nodes", nodes_);
                rebuildNodes();
            });
            connect(enabled, &QCheckBox::toggled, this, [this, i, node](bool checked) {
                auto updated = node;
                updated["enabled"] = checked;
                replace(i, updated);
            });
            menu->addAction(u"이름 변경"_s, this, [this, i, node, title] {
                bool ok = false;
                const auto name = QInputDialog::getText(this, u"이름 변경"_s, u"노드 이름"_s, QLineEdit::Normal, title, &ok);
                if (!ok || name.trimmed().isEmpty()) return;
                auto updated = node;
                updated["name"] = clipName(name);
                replace(i, updated);
            });
            menu->addAction(u"복제"_s, this, [this, i, node] {
                auto next = nodes_;
                next.insert(i + 1, node);
                change(next);
            });
            menu->addAction(u"복사"_s, this, [node] {
                auto* mime = new QMimeData;
                mime->setData("application/x-personalapo-node", QJsonDocument(node).toJson());
                QApplication::clipboard()->setMimeData(mime);
            });
            menu->addAction(u"위로 이동"_s, this, [this, i] { moveNode(i, i - 1); });
            menu->addAction(u"아래로 이동"_s, this, [this, i] { moveNode(i, i + 2); });
            menu->addAction(u"삭제"_s, this, [this, i] {
                auto next = nodes_;
                next.removeAt(i);
                change(next);
            });
            if (expanded) nodeDetails(outer, i, kind, node);
            panel->addWidget(card);
        }
        panel->addStretch();
    }

    void nodeDetails(QVBoxLayout* layout, int index, int kind, const QJsonObject& node)
    {
        if (kind == 0 || kind == 6)
        {
            const auto property = kind == 0 ? "gain" : "delayMs";
            auto* value = number(kind == 0 ? -100 : 0, kind == 0 ? 30 : 1000,
                node.value(property).toDouble(), kind == 0 ? " dB" : " ms");
            layout->addWidget(value);
            const auto commit = [this, index, value, node, property] {
                if (node.value(property).toDouble() == value->value()) return;
                auto updated = node;
                updated[property] = value->value();
                if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                replace(index, updated);
            };
            connect(value, &QDoubleSpinBox::editingFinished, this, commit);
            {
                auto* slider = new QSlider(Qt::Horizontal);
                slider->setAccessibleName(kind == 0 ? u"프리앰프 게인"_s : u"지연 시간"_s);
                const auto scale = [slider, kind](double numeric) {
                    const QSignalBlocker block(slider);
                    const int tick = qRound(numeric * 10);
                    slider->setRange(qMin(kind == 0 ? -200 : 0, tick), qMax(200, tick));
                    slider->setValue(tick);
                };
                scale(value->value());
                connect(value, &QDoubleSpinBox::valueChanged, slider, scale);
                layout->addWidget(slider);
                connect(slider, &QSlider::valueChanged, value, [value](int tenths) { const QSignalBlocker block(value); value->setValue(tenths / 10.0); });
                connect(slider, &QSlider::sliderReleased, this, commit);
                connect(slider, &QSlider::actionTriggered, this, [this, slider, commit](int action) {
                    if (action != QAbstractSlider::SliderMove && !slider->isSliderDown())
                        QTimer::singleShot(0, slider, commit);
                });
            }
        }
        else if (kind == 2)
        {
            const auto points = node.value("points").toArray();
            auto* plot = new ResponsePlot(node.value("enabled").toBool(true) ? points : QJsonArray{}, nodePanel_, true);
            const auto changePoint = [this, index, node, points](int row, double hz, double gain) {
                QList<QJsonObject> sorted;
                for (int i = 0; i < points.size(); ++i)
                {
                    if (i == row) continue;
                    const auto point = points.at(i).toObject();
                    if (qFuzzyCompare(point.value("hz").toDouble(), hz))
                    {
                        rebuildNodes();
                        return;
                    }
                    sorted.append(point);
                }
                sorted.append(QJsonObject{{"hz", hz}, {"gain", std::clamp(gain, -24.0, 24.0)}});
                std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
                    return a.value("hz").toDouble() < b.value("hz").toDouble();
                });
                QJsonArray next;
                for (const auto& point : sorted) next.append(point);
                auto updated = node;
                updated["points"] = next;
                if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                replace(index, updated);
            };
            plot->pointMoved = changePoint;
            plot->pointAdded = [changePoint](double hz, double gain) { changePoint(-1, hz, gain); };
            plot->pointDeleted = [this, index, node, points](int row) {
                auto next = points;
                next.removeAt(row);
                auto updated = node;
                updated["points"] = next;
                replace(index, updated);
            };
            plot->pointEdited = [this, index, node](int row) { editGraphic(index, node, row); };
            layout->addWidget(plot);
            auto* button = new QPushButton(u"주파수별 게인 편집"_s);
            layout->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, index, node] { editGraphic(index, node); });
        }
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
            auto* edit = new QPushButton(u"채널 믹싱 매트릭스"_s);
            layout->addWidget(edit);
            connect(edit, &QPushButton::clicked, this, [this, index, node] {
                QDialog dialog(this);
                dialog.resize(790, 470);
                dialog.setWindowTitle(u"채널 믹싱 매트릭스"_s);
                auto* rows = new QVBoxLayout(&dialog);
                rows->addWidget(new QLabel(u"행은 대상, 열은 입력입니다. 모두 0인 행은 변경하지 않습니다."_s));
                const auto& channels = ui::standardChannels();
                const int count = static_cast<int>(channels.size());
                auto* matrix = new QTableWidget(count, count);
                matrix->setHorizontalHeaderLabels(channels);
                matrix->setVerticalHeaderLabels(channels);
                rows->addWidget(matrix);
                const auto current = node.value("matrix").toObject();
                for (int row = 0; row < count; ++row)
                    for (int col = 0; col < count; ++col)
                    {
                        const auto values = current.value(channels.at(row)).toObject();
                        auto* coefficient = number(-100, 100, values.value(channels.at(col)).toDouble());
                        coefficient->setDecimals(6);
                        coefficient->setValue(values.value(channels.at(col)).toDouble());
                        coefficient->setSingleStep(0.01);
                        matrix->setCellWidget(row, col, coefficient);
                    }
                auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                rows->addWidget(buttons);
                connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
                connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
                if (dialog.exec() != QDialog::Accepted) return;
                QJsonObject next;
                for (int row = 0; row < count; ++row)
                {
                    QJsonObject values;
                    for (int col = 0; col < count; ++col)
                    {
                        const auto value = static_cast<QDoubleSpinBox*>(matrix->cellWidget(row, col))->value();
                        if (value != 0) values[channels.at(col)] = value;
                    }
                    if (!values.isEmpty()) next[channels.at(row)] = values;
                }
                auto updated = node;
                updated["matrix"] = next;
                if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                replace(index, updated);
            });
        }
        else if (kind == 1 || kind == 3)
        {
            const auto filters = node.value("filters").toArray();
            auto* plot = new ResponsePlot(node.value("enabled").toBool(true) ? filters : QJsonArray{}, nodePanel_);
            plot->pointMoved = [this, index, node, filters](int row, double hz, double gain) {
                auto next = filters;
                auto filter = next.at(row).toObject();
                filter["hz"] = hz;
                filter["gain"] = std::clamp(gain, -24.0, 24.0);
                next.replace(row, filter);
                auto updated = node;
                updated["filters"] = next;
                if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                replace(index, updated);
            };
            layout->addWidget(plot);
            auto* table = new QTreeWidget;
            table->setRootIsDecorated(false);
            table->setHeaderLabels({u"상태"_s, u"유형"_s, "Hz", "dB", "Q"});
            table->setMinimumHeight(96);
            table->setMaximumHeight(185);
            const QStringList types{u"로우패스"_s, u"하이패스"_s, u"밴드패스"_s, u"노치"_s,
                u"올패스"_s, u"피킹"_s, u"로우셸프"_s, u"하이셸프"_s};
            plot->pointEdited = [this, index, node, types](int row) { editFilter(index, node, row, types); };
            if (kind == 1 || filters.isEmpty())
                plot->pointAdded = [this, index, node, filters](double hz, double gain) {
                    auto next = filters;
                    next.append(QJsonObject{{"enabled", true}, {"type", 5}, {"hz", hz},
                        {"gain", std::clamp(gain, -24.0, 24.0)}, {"q", 1}});
                    auto updated = node;
                    updated["filters"] = next;
                    if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                    replace(index, updated);
                };
            plot->pointDeleted = [this, index, node, filters](int row) {
                auto next = filters;
                next.removeAt(row);
                auto updated = node;
                updated["filters"] = next;
                replace(index, updated);
            };
            for (const auto& val : filters)
            {
                const auto filter = val.toObject();
                new QTreeWidgetItem(table, {filter.value("enabled").toBool(true) ? u"켜짐"_s : u"꺼짐"_s,
                    types.value(filter.value("type").toInt(5)), QString::number(filter.value("hz").toDouble(1000)),
                    QString::number(filter.value("gain").toDouble()), QString::number(filter.value("q").toDouble(1))});
            }
            layout->addWidget(table);
            auto* buttons = new QHBoxLayout;
            if (kind == 1 || filters.isEmpty())
                tool(buttons, u"필터 추가"_s, [this, index, node, types] { editFilter(index, node, -1, types); });
            tool(buttons, u"선택 필터 편집"_s, [this, index, node, table, types] {
                const int row = table->indexOfTopLevelItem(table->currentItem());
                if (row >= 0) editFilter(index, node, row, types);
            });
            tool(buttons, u"선택 필터 삭제"_s, [this, index, node, filters, table] {
                const int row = table->indexOfTopLevelItem(table->currentItem());
                if (row < 0) return;
                auto next = filters;
                next.removeAt(row);
                auto updated = node;
                updated["filters"] = next;
                if (updated.contains("text")) updated["legacyText"] = updated.take("text");
                replace(index, updated);
            });
            if (kind == 1)
            {
                for (const int direction : {-1, 1})
                    tool(buttons, direction < 0 ? u"위로"_s : u"아래로"_s, [this, index, node, table, filters, direction] {
                        const int from = table->indexOfTopLevelItem(table->currentItem());
                        if (from < 0 || from + direction < 0 || from + direction >= filters.size()) return;
                        auto next = filters;
                        const auto filter = next.takeAt(from);
                        next.insert(from + direction, filter);
                        auto updated = node;
                        updated["filters"] = next;
                        replace(index, updated);
                    });
            }
            buttons->addStretch();
            layout->addLayout(buttons);
        }
        else
        {
            if (kind == 7 || kind == 8 || kind == 9)
            {
                auto* selectFile = new QPushButton(u"참조 파일 선택 (초안)"_s);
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

    void editGraphic(int index, const QJsonObject& node, int selected = -1)
    {
        QDialog dialog(this);
        dialog.setWindowTitle(u"그래픽 EQ 포인트"_s);
        auto* layout = new QVBoxLayout(&dialog);
        auto* table = new QTableWidget(0, 2);
        table->setHorizontalHeaderLabels({"Hz", "dB"});
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        layout->addWidget(table);
        const auto append = [table](double hz, double gain) {
            const int row = table->rowCount();
            table->insertRow(row);
            table->setCellWidget(row, 0, number(20, 20000, hz));
            table->setCellWidget(row, 1, number(-24, 24, gain));
        };
        for (const auto& entry : node.value("points").toArray())
            append(entry.toObject().value("hz").toDouble(), entry.toObject().value("gain").toDouble());
        if (selected >= 0 && selected < table->rowCount())
        {
            table->setCurrentCell(selected, 0);
            table->cellWidget(selected, 0)->setFocus();
        }
        auto* row = new QHBoxLayout;
        tool(row, u"포인트 추가"_s, [append] { append(1000, 0); });
        tool(row, u"포인트 삭제"_s, [table] {
            if (table->currentRow() >= 0) table->removeRow(table->currentRow());
        });
        layout->addLayout(row);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        if (dialog.exec() != QDialog::Accepted) return;
        QList<std::pair<double, double>> values;
        for (int row = 0; row < table->rowCount(); ++row)
            values.append({static_cast<QDoubleSpinBox*>(table->cellWidget(row, 0))->value(),
                static_cast<QDoubleSpinBox*>(table->cellWidget(row, 1))->value()});
        std::sort(values.begin(), values.end());
        QJsonArray points;
        double last = 0;
        for (const auto& [hz, gain] : values)
        {
            if (hz == last)
            {
                QMessageBox::warning(this, "personalAPO", u"같은 주파수의 포인트가 있습니다. 이전 값을 유지합니다."_s);
                return;
            }
            points.append(QJsonObject{{"hz", hz}, {"gain", gain}});
            last = hz;
        }
        auto updated = node;
        updated["points"] = points;
        if (updated.contains("text")) updated["legacyText"] = updated.take("text");
        replace(index, updated);
    }

    void editFilter(int index, const QJsonObject& node, int row, const QStringList& types)
    {
        auto filters = node.value("filters").toArray();
        const auto old = row >= 0 ? filters.at(row).toObject() : QJsonObject{};
        QDialog editor(this);
        editor.setWindowTitle(u"파라메트릭 EQ 필터"_s);
        QFormLayout fields(&editor);
        auto* enabled = new ui::KeyboardCheckBox;
        enabled->setChecked(old.value("enabled").toBool(true));
        auto* type = new QComboBox;
        type->addItems(types);
        type->setCurrentIndex(old.value("type").toInt(5));
        auto* hz = number(20, 20000, old.value("hz").toDouble(1000), " Hz");
        auto* gain = number(-24, 24, old.value("gain").toDouble(), " dB");
        auto* q = number(0.1, 30, old.value("q").toDouble(1));
        fields.addRow(u"활성 상태"_s, enabled);
        fields.addRow(u"유형"_s, type);
        fields.addRow(u"주파수"_s, hz);
        fields.addRow(u"게인"_s, gain);
        fields.addRow("Q", q);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        fields.addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, &editor, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &editor, &QDialog::reject);
        if (editor.exec() != QDialog::Accepted) return;
        const QJsonObject filter{{"enabled", enabled->isChecked()}, {"type", type->currentIndex()},
            {"hz", hz->value()}, {"gain", gain->value()}, {"q", q->value()}};
        if (row < 0) filters.append(filter);
        else filters.replace(row, filter);
        auto updated = node;
        updated["filters"] = filters;
        if (updated.contains("text")) updated["legacyText"] = updated.take("text");
        replace(index, updated);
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
        if (!selected.isEmpty()) devicePresets_->setCurrentText(selected);
    }

    void rebuildPresets()
    {
        rebuildDevicePresets();
        programs_->refresh();
    }

    QString currentPreset() const
    {
        return devicePresets_->currentText();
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
            const auto path = QFileDialog::getOpenFileName(this, u"프리셋 가져오기"_s, {}, "personalAPO (*.json)");
            if (path.isEmpty()) return;
            const auto incoming = readJson(path).object();
            if (incoming.value("version").toInt() != 1 || !incoming.value("preset").toObject().value("nodes").isArray())
            {
                QMessageBox::warning(this, "personalAPO", u"지원하지 않는 프리셋 파일입니다."_s);
                return;
            }
            const auto name = newPresetName(incoming.value("name").toString());
            if (name.isEmpty()) return;
            auto all = presets();
            all[name] = incoming.value("preset");
            storePresets(all);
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
        const auto result = ui::replaceConfig(path, backupDirectory(), current.bytes, original.bytes);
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
        auto* startup = new ui::KeyboardCheckBox;
        const auto manager = QDir::toNativeSeparators(QCoreApplication::applicationDirPath() + "/PersonalApoManager.exe");
        const auto runEntry = '"' + manager + '"';
        auto* startupSettings = new QSettings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            QSettings::NativeFormat, startup);
        constexpr const char* startupKey = "personalAPO Manager";
        startup->setChecked(startupSettings->contains(startupKey));
#ifdef Q_OS_WIN
        startup->setEnabled(QFileInfo::exists(manager) || startup->isChecked());
#else
        startup->setEnabled(false);
#endif
        connect(startup, &QCheckBox::clicked, this, [this, startup, startupSettings, runEntry, manager, startupKey](bool enabled) {
            if (enabled && QFileInfo::exists(manager)) startupSettings->setValue(startupKey, runEntry);
            else if (!enabled) startupSettings->remove(startupKey);
            startupSettings->sync();
            if (startupSettings->status() != QSettings::NoError ||
                startupSettings->contains(startupKey) != enabled)
            {
                startup->setChecked(startupSettings->contains(startupKey));
                QMessageBox::warning(this, "personalAPO", u"시작 프로그램 설정을 저장하지 못했습니다."_s);
            }
        });
        options->addRow(u"Windows 로그인 시 Manager 실행"_s, startup);
        auto* confirmClose = new ui::KeyboardCheckBox;
        confirmClose->setChecked(data_.value("confirmClose").toBool());
        connect(confirmClose, &QCheckBox::clicked, this, [this](bool enabled) {
            data_["confirmClose"] = enabled;
            save();
        });
        options->addRow(u"편집 창을 닫을 때 확인"_s, confirmClose);
        auto* alerts = new ui::KeyboardCheckBox(u"준비 중"_s);
        alerts->setEnabled(false);
        options->addRow(u"복구 알림 설정"_s, alerts);
        options->addRow(u"자동 복구"_s, new QLabel(u"트레이의 자동 복구 검증 (Dry-run)에서 설정"_s));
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
    QCheckBox* live_{};
    QPushButton *apply_{}, *install_{}, *remove_{};
    QVBoxLayout* details_{};
    NodePanel* nodePanel_{};
    QComboBox *devicePresets_{}, *theme_{};
    QPlainTextEdit* diagnostics_{};
};
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    ui::setSystemFont();
    app.setWindowIcon(QIcon(":/theme/app.png"));
    const auto directory = dataDirectory();
    if (directory.startsWith('/') || !QDir().mkpath(directory + "/Manager")) return 1;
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
}
